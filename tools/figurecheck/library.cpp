// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file library.cpp
 * @brief The figure check's synthetic content library: the files, and the JSON they are made of.
 *        See library.h.
 */

#include "library.h"

#include "checktool.h"
#include "checktool_gzip.h" // the compressor, for the files the gzip checks write

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace figurecheck {

// ================================================================================================
// The synthetic library
// ================================================================================================
//
// One base figure — a box of eight vertices, two material zones, three bones — and the morph
// files a character is made of. Every id that CAN have a space in it has one: that is the first
// thing real content does that a reader written against tidy ids gets wrong.

// Writes @p document to @p path. A write that fails is a FAILED CHECK, said once per file
// (checktool::writeFile): every check that then reads the file would fail too, and none of them
// would say why (a full or read-only temp folder).
void writeJson(const fs::path& path, const json& document) {
    checktool::writeFile(path, document.dump(1));
}

// "Some Character Head" -> "Some%20Character%20Head", as a reference spells it.
std::string encoded(const std::string& id) {
    std::string out;
    for (const char c : id) {
        if (c == ' ') {
            out += "%20";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

// A gzip stream of @p text — how the format's files are usually stored. @p statedSize, where it
// is not negative, is written in the trailer in place of the text's real size (checktool_gzip.h).
std::vector<std::uint8_t> gzipOf(const std::string& text, long long statedSize) {
    return checktool::gzip(text, statedSize);
}

// Writes @p document gzip-compressed (see gzipOf for @p statedSize).
void writeGzipJson(const fs::path& path, const json& document, long long statedSize) {
    const std::vector<std::uint8_t> bytes = gzipOf(document.dump(), statedSize);
    checktool::writeFile(path, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

static const char* kFigureFile = "/data/Maker/Figure/Figure.dsf";

static json xyz(double x, double y, double z) {
    return json::array({{{"id", "x"}, {"value", x}}, {{"id", "y"}, {"value", y}}, {{"id", "z"}, {"value", z}}});
}

json bone(const std::string& id, const std::string& type, const std::string& parent, double y) {
    json node = {{"id", id}, {"name", id}, {"type", type}, {"rotation_order", "YZX"},
                 {"center_point", xyz(0, y, 0)}, {"orientation", xyz(0, 0, 0)}};
    if (!parent.empty()) {
        node["parent"] = "#" + encoded(parent);
    }
    return node;
}

// The base figure: a box, x and z within ±10, y from 0 to 100. Five faces of "Skin", the top face
// "Eye Moisture" (a zone whose name has a space in it).
json baseFigure() {
    json vertices = json::array();
    for (const double y : {0.0, 100.0}) {
        for (const auto& [x, z] : std::initializer_list<std::pair<double, double>>{
                 {-10, -10}, {10, -10}, {10, 10}, {-10, 10}}) {
            vertices.push_back({x, y, z});
        }
    }
    const json polylist = json::array({{0, 0, 0, 1, 2, 3}, {0, 0, 0, 4, 5, 1}, {0, 0, 1, 5, 6, 2},
                                       {0, 0, 2, 6, 7, 3}, {0, 0, 3, 7, 4, 0}, {0, 1, 4, 7, 6, 5}});
    json weights = json::array();
    for (int v = 0; v < 8; ++v) {
        weights.push_back({v, 1.0});
    }
    return {
        {"file_version", "0.6.0.0"},
        {"asset_info", {{"id", kFigureFile}, {"type", "figure"}}},
        {"geometry_library",
         json::array({{{"id", "geometry"},
                       {"type", "polygon_mesh"},
                       {"vertices", {{"count", 8}, {"values", vertices}}},
                       {"polygon_groups", {{"count", 1}, {"values", {"All"}}}},
                       {"polygon_material_groups", {{"count", 2}, {"values", {"Skin", "Eye Moisture"}}}},
                       {"polylist", {{"count", 6}, {"values", polylist}}}}})},
        {"node_library", json::array({bone("Figure", "figure", "", 0), bone("hip", "bone", "Figure", 50),
                                      bone("chest", "bone", "hip", 80)})},
        {"modifier_library",
         json::array({{{"id", "SkinBinding"},
                       {"skin",
                        {{"node", "#Figure"},
                         {"geometry", "#geometry"},
                         {"vertex_count", 8},
                         {"joints", json::array({{{"id", "hip"},
                                                  {"node", "#hip"},
                                                  {"node_weights", {{"count", 8}, {"values", weights}}}}})}}}}})},
        {"scene",
         {{"nodes", json::array({{{"id", "Figure"},
                                  {"url", "#Figure"},
                                  {"geometries", json::array({{{"id", "geometry-1"}, {"url", "#geometry"}}})}}})}}}};
}

json push(const std::string& url) {
    return {{"op", "push"}, {"url", url}};
}
json push(double value) {
    return {{"op", "push"}, {"val", value}};
}
const json kMult = {{"op", "mult"}};

// "<output> += <driver's value> x <factor>", in the stage given ("" = the default, sum).
json drives(const std::string& driverId, const std::string& output, double factor,
            const std::string& stage) {
    json formula = {{"output", output},
                    {"operations", json::array({push("Figure:#" + encoded(driverId) + "?value"),
                                                push(factor), kMult})}};
    if (!stage.empty()) {
        formula["stage"] = stage;
    }
    return formula;
}

// A reference to another morph file's value channel: "Figure:/data/…/<folder>/<file>.dsf#<id>?value".
std::string valueOf(const std::string& folder, const std::string& file, const std::string& id) {
    return std::string("Figure:") + kMorphs + "/" + encoded(folder) + "/" + encoded(file) + ".dsf#" +
           encoded(id) + "?value";
}

// One modifier file: a channel limited to [lo, hi], a morph moving @p vertex (none when negative),
// and its formulas. @p vertexCount is what the morph says its geometry has.
static void writeModifier(const fs::path& library, const std::string& folder, const std::string& file,
                   const std::string& id, int vertex, json formulas = json::array(), double lo = 0.0,
                   double hi = 1.0, int vertexCount = 8) {
    json modifier = {{"id", id},
                     {"name", id},
                     {"parent", std::string(kFigureFile) + "#Figure"},
                     {"channel",
                      {{"id", "value"}, {"type", "float"}, {"value", 0}, {"min", lo}, {"max", hi}, {"clamped", true}}}};
    if (vertex >= 0) {
        modifier["morph"] = {{"vertex_count", vertexCount},
                             {"deltas", {{"count", 1}, {"values", json::array({{vertex, 1.0, 2.0, 3.0}})}}}};
    }
    if (!formulas.empty()) {
        modifier["formulas"] = std::move(formulas);
    }
    writeJson(library / "data/Maker/Figure/Morphs/Maker" / folder / (file + ".dsf"),
              {{"file_version", "0.6.0.0"},
               {"asset_info", {{"id", std::string(kMorphs) + "/" + encoded(folder) + "/" + encoded(file) + ".dsf"},
                               {"type", "modifier"}}},
               {"modifier_library", json::array({modifier})}});
}

// A modifier file of the base figure's "Base" folder whose channel has NO limits: a morph moving
// @p vertex, and its formulas.
static void writeUnlimited(const fs::path& library, const std::string& id, int vertex, json formulas = json::array()) {
    json modifier = {{"id", id},
                     {"channel", {{"id", "value"}, {"type", "float"}, {"value", 0}, {"clamped", false}}},
                     {"morph", {{"vertex_count", 8},
                                {"deltas", {{"count", 1}, {"values", json::array({{vertex, 1.0, 2.0, 3.0}})}}}}}};
    if (!formulas.empty()) {
        modifier["formulas"] = std::move(formulas);
    }
    writeJson(library / "data/Maker/Figure/Morphs/Maker/Base" / (id + ".dsf"),
              {{"file_version", "0.6.0.0"}, {"modifier_library", json::array({modifier})}});
}

// The folder of the synthetic library's pose-corrective pack (under the figure's Morphs/Maker).
static const char* kPack = "Base Correctives";

// A corrective's driver: "<id> += the hip's bend x 0.01" (the "sum" stage).
static json hipDriven(const std::string& id) {
    return {{"output", "Figure:#" + encoded(id) + "?value"},
            {"operations", json::array({push(std::string("hip:") + kFigureFile + "#hip?rotation/x"), push(0.01), kMult})}};
}

// A corrective's gate: "<id> x= @p operations" (the "mult" stage).
static json gatedBy(const std::string& id, json operations) {
    return {{"output", "Figure:#" + encoded(id) + "?value"}, {"stage", "mult"}, {"operations", std::move(operations)}};
}

// A scene modifier: the dial a preset sets on the figure node @p parent.
json dial(const std::string& folder, const std::string& file, const std::string& id, double value,
          const std::string& parent) {
    return {{"id", id},
            {"url", std::string(kMorphs) + "/" + encoded(folder) + "/" + encoded(file) + ".dsf#" + encoded(id)},
            {"parent", "#" + encoded(parent)},
            {"channel", {{"id", "value"}, {"type", "float"}, {"current_value", value}}}};
}

json figureNode() {
    return {{"id", "Figure"},
            {"url", std::string(kFigureFile) + "#Figure"},
            {"geometries", json::array({{{"id", "geometry"}, {"url", std::string(kFigureFile) + "#geometry"}}})}};
}

json preset(json nodes, json modifiers) {
    return {{"file_version", "0.6.0.0"},
            {"asset_info", {{"type", "character"}}},
            {"scene", {{"nodes", std::move(nodes)}, {"modifiers", std::move(modifiers)}}}};
}

// The character: one control that drives her head, her body and her feet (and gates a pose
// corrective of hers), with the base morphs her head takes off or drives by id alone.
static void writeCharacter(const fs::path& library) {
    // The character's one dial: it drives her head, her body and her feet — and, as a GATE (the
    // "mult" stage), a pose corrective of hers, which must not be added to her shape.
    writeModifier(library, character, "Some Character", "Some Character-0x1a", -1,
                  json::array({drives("Some Character-0x1a", valueOf(character, "Some Character Head", "Some Character Head"), 1.0),
                               drives("Some Character-0x1a", valueOf(character, "Some Character Body", "Some Character Body"), 1.0),
                               drives("Some Character-0x1a", valueOf(character, "Feet", "XTFeet"), 1.0),
                               drives("Some Character-0x1a", valueOf(character, "Corrective", "Corrective"), 1.0, "mult")}));
    // The head: moves the chest joint up 3 with it, takes the base navel OFF (drives it by -1), and
    // drives the toes by id ALONE — no file in the reference.
    writeModifier(library, character, "Some Character Head", "Some Character Head", 4,
                  json::array({drives("Some Character Head", std::string("chest:") + kFigureFile + "#chest?center_point/y", 3.0),
                               drives("Some Character Head", valueOf("Base", "Navel", "Navel"), -1.0),
                               drives("Some Character Head", "Figure:#Toes?value", 0.5)}));
    // The body: also sets the figure's height (scale/general of the figure node, -10%).
    writeModifier(library, character, "Some Character Body", "Some Character Body", 0,
                  json::array({drives("Some Character Body", std::string("Figure:") + kFigureFile + "#Figure?scale/general", -0.1)}));
    writeModifier(library, character, "Feet", "XTFeet", 1);
    // A pose corrective: driven by a joint's rotation, gated by the character.
    writeModifier(library, character, "Corrective", "Corrective", 2,
                  json::array({{{"output", "Figure:#Corrective?value"},
                                {"operations", json::array({push(std::string("hip:") + kFigureFile + "#hip?rotation/x"),
                                                            push(0.01), kMult})}}}));
    writeModifier(library, "Base", "Navel", "Navel", 3);
    writeModifier(library, "Base", "Toes", "Toes", 5);
}

// Controls and shapes of the base figure, each written for one rule of the walk: two splines, a
// morph made for another geometry, a file that is not well typed, a morph that is nowhere, a
// shape that is on by default, and the rest of the formula vocabulary.
static void writeControlsAndShapes(const fs::path& library) {
    // A control that shapes one morph below zero and another above it: two splines.
    writeModifier(library, "Base", "Size", "Size", -1,
                  json::array({{{"output", valueOf("Base", "Small", "Small")},
                                {"operations", json::array({push("Figure:#Size?value"),
                                                            {{"op", "push"}, {"val", {-1, 1, 0, 0, 0}}},
                                                            {{"op", "push"}, {"val", {0, 0, 0, 0, 0}}},
                                                            push(2.0), {{"op", "spline_tcb"}}})}},
                               {{"output", valueOf("Base", "Large", "Large")},
                                {"operations", json::array({push("Figure:#Size?value"),
                                                            {{"op", "push"}, {"val", {0, 0}}},
                                                            {{"op", "push"}, {"val", {1, 1}}},
                                                            push(2.0), {{"op", "spline_linear"}}})}}}),
                  -1.0, 1.0);
    writeModifier(library, "Base", "Small", "Small", 6);
    writeModifier(library, "Base", "Large", "Large", 7);
    // A morph made for a geometry of 99 vertices.
    writeModifier(library, "Base", "Other Geometry", "Other Geometry", 0, json::array(), 0.0, 1.0, 99);

    // A morph file that is not well typed: a delta whose x is a string, and — beside one formula
    // that drives the body — two entries that are no formulas at all.
    writeJson(library / "data/Maker/Figure/Morphs/Maker/Base/Broken.dsf",
              {{"file_version", "0.6.0.0"},
               {"modifier_library",
                json::array({{{"id", "Broken"},
                              {"channel", {{"id", "value"}, {"value", 0}, {"min", 0}, {"max", 1}, {"clamped", true}}},
                              {"morph", {{"vertex_count", 8},
                                         {"deltas", {{"count", 1}, {"values", json::array({json::array({4, "0.1", 0, 0})})}}}}},
                              {"formulas", json::array({nullptr,
                                                        {{"output", 7}},
                                                        drives("Broken", valueOf(character, "Some Character Body", "Some Character Body"), 1.0)})}}})}});

    // A head that drives, by id ALONE, a morph no file of the library defines.
    writeModifier(library, "Base", "Lone Head", "Lone Head", 4,
                  json::array({drives("Lone Head", "Figure:#Nowhere?value", 0.5)}));

    // A shape that is ON by default (its file's value is 1).
    writeJson(library / "data/Maker/Figure/Morphs/Maker/Base/Default On.dsf",
              {{"file_version", "0.6.0.0"},
               {"modifier_library",
                json::array({{{"id", "Default On"},
                              {"channel", {{"id", "value"}, {"value", 1}, {"min", 0}, {"max", 1}, {"clamped", true}}},
                              {"morph", {{"vertex_count", 8}, {"deltas", {{"count", 1}, {"values", {{6, 1.0, 2.0, 3.0}}}}}}}}})}});

    // A control whose formulas use the rest of the vocabulary — a reciprocal, a negation, a step
    // between two knots — and one operation nobody knows.
    const std::string ratio = "Figure:#Ratio?value";
    writeModifier(library, "Base", "Ratio", "Ratio", -1,
                  json::array({{{"output", valueOf("Base", "Reciprocal", "Reciprocal")},
                                {"operations", json::array({push(ratio), {{"op", "inv"}}})}},
                               {{"output", valueOf("Base", "Negated", "Negated")},
                                {"operations", json::array({push(ratio), {{"op", "neg"}}})}},
                               {{"output", valueOf("Base", "Stepped", "Stepped")},
                                {"operations", json::array({push(ratio),
                                                            {{"op", "push"}, {"val", {0, 0}}},
                                                            {{"op", "push"}, {"val", {8, 1}}},
                                                            push(2.0), {{"op", "spline_constant"}}})}},
                               {{"output", valueOf("Base", "Mystery", "Mystery")},
                                {"operations", json::array({push(ratio), {{"op", "frobnicate"}}})}}}),
                  0.0, 8.0);
    writeModifier(library, "Base", "Reciprocal", "Reciprocal", 1);
    writeModifier(library, "Base", "Negated", "Negated", 3, json::array(), -8.0, 8.0);
    writeModifier(library, "Base", "Stepped", "Stepped", 5);
    writeModifier(library, "Base", "Mystery", "Mystery", 7);

    // A BODY made for a geometry of 99 vertices, with what a body's modifier carries: a joint
    // centre it moves, the figure's height, and a shape it drives.
    writeModifier(library, "Base", "Foreign Body", "Foreign Body", 0,
                  json::array({drives("Foreign Body", std::string("chest:") + kFigureFile + "#chest?center_point/y", 3.0),
                               drives("Foreign Body", std::string("Figure:") + kFigureFile + "#Figure?scale/general", 0.5),
                               drives("Foreign Body", valueOf("Base", "Large", "Large"), 1.0)}),
                  0.0, 1.0, 99);
    // … and a CONTROL that says the same count but has no shape of its own (no deltas): a count
    // on a morph that moves nothing says nothing, and what the control drives is applied.
    {
        json control = {{"id", "Foreign Control"},
                        {"channel", {{"id", "value"}, {"value", 0}, {"min", 0}, {"max", 1}, {"clamped", true}}},
                        {"morph", {{"vertex_count", 99}, {"deltas", {{"count", 0}, {"values", json::array()}}}}},
                        {"formulas", json::array({drives("Foreign Control", valueOf("Base", "Large", "Large"), 1.0)})}};
        writeJson(library / "data/Maker/Figure/Morphs/Maker/Base/Foreign Control.dsf",
                  {{"file_version", "0.6.0.0"}, {"modifier_library", json::array({control})}});
    }

    // LOOPS, none of them limited. Two shapes that drive each other and double on the way, with a
    // shape that hangs below the loop; a shape whose own formula reads it; and two that drive
    // each other by a half, which converges (to 4/3 and 2/3 of the dial).
    writeUnlimited(library, "Loop A", 1,
                   json::array({drives("Loop A", valueOf("Base", "Loop B", "Loop B"), 2.0),
                                drives("Loop A", valueOf("Base", "Below Loop", "Below Loop"), 0.5)}));
    writeUnlimited(library, "Loop B", 3, json::array({drives("Loop B", valueOf("Base", "Loop A", "Loop A"), 2.0)}));
    writeUnlimited(library, "Below Loop", 5);
    writeUnlimited(library, "Echo", 6, json::array({drives("Echo", valueOf("Base", "Echo", "Echo"), 2.0)}));
    // … and two that multiply each other out of the numbers within three rounds.
    writeUnlimited(library, "Burst A", 1, json::array({drives("Burst A", valueOf("Base", "Burst B", "Burst B"), 1e200)}));
    writeUnlimited(library, "Burst B", 3, json::array({drives("Burst B", valueOf("Base", "Burst A", "Burst A"), 1e200)}));
    writeUnlimited(library, "Calm A", 1, json::array({drives("Calm A", valueOf("Base", "Calm B", "Calm B"), 0.5)}));
    writeUnlimited(library, "Calm B", 3, json::array({drives("Calm B", valueOf("Base", "Calm A", "Calm A"), 0.5)}));
    // Controls that take the figure's whole height away, and all but a hundredth of it.
    const std::string height = std::string("Figure:") + kFigureFile + "#Figure?scale/general";
    writeModifier(library, "Base", "No Height", "No Height", -1, json::array({drives("No Height", height, -1.0)}));
    writeModifier(library, "Base", "Speck", "Speck", -1, json::array({drives("Speck", height, -0.99)}));

    // A control whose formulas are NOT WELL FORMED: a "mult" with one operand, and a spline with
    // no knots.
    writeModifier(library, "Base", "Lame", "Lame", -1,
                  json::array({{{"output", valueOf("Base", "Half Mult", "Half Mult")},
                                {"operations", json::array({push("Figure:#Lame?value"), kMult})}},
                               {{"output", valueOf("Base", "Knotless", "Knotless")},
                                {"operations", json::array({push("Figure:#Lame?value"), push(0.0), {{"op", "spline_tcb"}}})}}}));
    writeModifier(library, "Base", "Half Mult", "Half Mult", 1);
    writeModifier(library, "Base", "Knotless", "Knotless", 3);

    // A shape behind a gate that says nothing: a "mult"-stage formula whose program is empty.
    writeModifier(library, "Base", "Mute Gate", "Mute Gate", 2,
                  json::array({gatedBy("Mute Gate", json::array())}));
}

// A follower figure with a morph of its own.
static void writeFollower(const fs::path& library) {
    // A follower figure: one quad, the zone name the figure's own top face has, a root node whose
    // id has a space in it, and a morph of its own.
    writeJson(library / "data/Maker/Lashes/Lashes.dsf",
              {{"file_version", "0.6.0.0"},
               {"asset_info", {{"id", "/data/Maker/Lashes/Lashes.dsf"}, {"type", "figure"}}},
               {"geometry_library",
                json::array({{{"id", "Lashes Shape"},
                              {"vertices", {{"count", 4}, {"values", {{-1, 90, 10}, {1, 90, 10}, {1, 91, 10}, {-1, 91, 10}}}}},
                              {"polygon_groups", {{"count", 1}, {"values", {"All"}}}},
                              {"polygon_material_groups", {{"count", 1}, {"values", {"Eye Moisture"}}}},
                              {"polylist", {{"count", 1}, {"values", {{0, 0, 0, 1, 2, 3}}}}}}})},
               {"node_library", json::array({bone("Lashes Figure", "figure", "", 0),
                                             bone("lash", "bone", "Lashes Figure", 90)})},
               {"scene",
                {{"nodes", json::array({{{"id", "Lashes Figure"},
                                         {"url", "#Lashes%20Figure"},
                                         {"geometries", json::array({{{"id", "Lashes Shape-1"}, {"url", "#Lashes%20Shape"}}})}}})}}}});
    writeJson(library / "data/Maker/Lashes/Morphs/Maker/Base/Lash Length.dsf",
              {{"file_version", "0.6.0.0"},
               {"modifier_library",
                json::array({{{"id", "Lash Length"},
                              {"channel", {{"id", "value"}, {"value", 0}, {"min", 0}, {"max", 1}, {"clamped", true}}},
                              {"morph", {{"vertex_count", 4}, {"deltas", {{"count", 1}, {"values", {{0, 9.0, 9.0, 9.0}}}}}}}}})}});
}

// A file of base materials that scene materials extend.
static void writeShaderFile(const fs::path& library) {
    // A shader file: a base material (its id has a space in it) that scene materials extend.
    writeJson(library / "data/Maker/Shaders/Shader.dsf",
              {{"file_version", "0.6.0.0"},
               {"material_library",
                json::array({{{"id", "Skin Base"},
                              {"diffuse", {{"channel", {{"id", "diffuse"}, {"type", "float_color"}, {"value", {0.9, 0.1, 0.1}}}}}}}})}});
}

// The base figure's pose-corrective pack, the switch and the dial that gate two of its
// correctives, and the correctives that can and cannot be carried.
static void writeCorrectivePack(const fs::path& library) {
    // A pose-corrective PACK — a folder the scan always reads, by its name — and the switch that
    // gates it: a boolean channel, on by default, in a file of its own.
    writeJson(library / "data/Maker/Figure/Morphs/Maker/Base/Correctives On.dsf",
              {{"file_version", "0.6.0.0"},
               {"modifier_library",
                json::array({{{"id", "Correctives On"},
                              {"channel", {{"id", "value"}, {"type", "bool"}, {"value", true}}}}})}});
    writeModifier(library, kPack, "Gated Corrective", "Gated Corrective", 2,
                  json::array({hipDriven("Gated Corrective"),
                               gatedBy("Gated Corrective", json::array({push(valueOf("Base", "Correctives On", "Correctives On"))}))}));

    // A corrective of the pack that was made for a geometry of 99 vertices.
    writeModifier(library, kPack, "Foreign Corrective", "Foreign Corrective", 2,
                  json::array({hipDriven("Foreign Corrective")}), 0.0, 1.0, 99);

    // A dial (2 by default, 0 to 4) that a corrective's weight is DIVIDED by: a gate of
    // "push <dial>, inv".
    writeJson(library / "data/Maker/Figure/Morphs/Maker/Base/Fit.dsf",
              {{"file_version", "0.6.0.0"},
               {"modifier_library",
                json::array({{{"id", "Fit"},
                              {"channel", {{"id", "value"}, {"value", 2}, {"min", 0}, {"max", 4}, {"clamped", true}}}}})}});
    writeModifier(library, kPack, "Divided Corrective", "Divided Corrective", 2,
                  json::array({hipDriven("Divided Corrective"),
                               gatedBy("Divided Corrective",
                                       json::array({push(valueOf("Base", "Fit", "Fit")), {{"op", "inv"}}}))}));

    // A corrective whose GATE is not well formed in the same way: the switch, and a "mult" with
    // nothing to multiply it by.
    writeModifier(library, kPack, "Lame Gate Corrective", "Lame Gate Corrective", 2,
                  json::array({hipDriven("Lame Gate Corrective"),
                               gatedBy("Lame Gate Corrective",
                                       json::array({push(valueOf("Base", "Correctives On", "Correctives On")), kMult}))}));

    // GATES NAMED BY ID ALONE. Two files of the pack, the first read before the second: a
    // corrective gated by a switch its file does not define and no file is named after; then
    // that switch itself (on by default) with a corrective of its own file behind it.
    writeModifier(library, kPack, "A Early Corrective", "Early Corrective", 2,
                  json::array({hipDriven("Early Corrective"),
                               gatedBy("Early Corrective", json::array({push("Figure:#Hidden%20Switch?value")}))}));
    {
        json late = {{"id", "Late Corrective"},
                     {"channel", {{"id", "value"}, {"value", 0}, {"min", 0}, {"max", 1}, {"clamped", true}}},
                     {"morph", {{"vertex_count", 8}, {"deltas", {{"count", 1}, {"values", {{2, 1.0, 2.0, 3.0}}}}}}},
                     {"formulas", json::array({hipDriven("Late Corrective"),
                                               gatedBy("Late Corrective", json::array({push("#Hidden%20Switch?value")}))})}};
        writeJson(library / "data/Maker/Figure/Morphs/Maker" / kPack / "M Late Corrective.dsf",
                  {{"file_version", "0.6.0.0"},
                   {"modifier_library",
                    json::array({{{"id", "Hidden Switch"}, {"channel", {{"id", "value"}, {"type", "bool"}, {"value", true}}}},
                                 late})}});
    }
    // … and a corrective gated, by id alone, by a switch that a file of the figure's Morphs
    // folder is NAMED AFTER (on by default; nothing dials it).
    writeJson(library / "data/Maker/Figure/Morphs/Maker/Base/Named Switch.dsf",
              {{"file_version", "0.6.0.0"},
               {"modifier_library",
                json::array({{{"id", "Named Switch"}, {"channel", {{"id", "value"}, {"type", "bool"}, {"value", true}}}}})}});
    writeModifier(library, kPack, "Named Gate Corrective", "Named Gate Corrective", 2,
                  json::array({hipDriven("Named Gate Corrective"),
                               gatedBy("Named Gate Corrective", json::array({push("Figure:#Named%20Switch?value")}))}));

    // A switch whose file states its default as `current_value` alone, and a corrective behind it.
    writeJson(library / "data/Maker/Figure/Morphs/Maker/Base/Current Switch.dsf",
              {{"file_version", "0.6.0.0"},
               {"modifier_library",
                json::array({{{"id", "Current Switch"},
                              {"channel", {{"id", "value"}, {"type", "bool"}, {"current_value", true}}}}})}});
    writeModifier(library, kPack, "Current Gate Corrective", "Current Gate Corrective", 2,
                  json::array({hipDriven("Current Gate Corrective"),
                               gatedBy("Current Gate Corrective",
                                       json::array({push(valueOf("Base", "Current Switch", "Current Switch"))}))}));

    // Correctives of the pack that cannot be carried — one whose driver ends in an operation
    // nobody knows, one that takes the reciprocal of a joint's angle — and two that can: a
    // straight ramp (spline_linear) and a smooth one (spline_tcb) over the hip's bend.
    const std::string hipBend = std::string("hip:") + kFigureFile + "#hip?rotation/x";
    json odd = hipDriven("Odd Corrective");
    odd["operations"].push_back({{"op", "frobnicate"}});
    writeModifier(library, kPack, "Odd Corrective", "Odd Corrective", 2, json::array({odd}));
    writeModifier(library, kPack, "Inverse Corrective", "Inverse Corrective", 2,
                  json::array({{{"output", "Figure:#Inverse%20Corrective?value"},
                                {"operations", json::array({push(hipBend), {{"op", "inv"}}})}}}));
    writeModifier(library, kPack, "Linear Corrective", "Linear Corrective", 2,
                  json::array({{{"output", "Figure:#Linear%20Corrective?value"},
                                {"operations", json::array({push(hipBend),
                                                            {{"op", "push"}, {"val", {0, 0}}},
                                                            {{"op", "push"}, {"val", {90, 1}}},
                                                            push(2.0), {{"op", "spline_linear"}}})}}}));
    writeModifier(library, kPack, "Smooth Corrective", "Smooth Corrective", 2,
                  json::array({{{"output", "Figure:#Smooth%20Corrective?value"},
                                {"operations", json::array({push(hipBend),
                                                            {{"op", "push"}, {"val", {0, 0, 0, 0, 0}}},
                                                            {{"op", "push"}, {"val", {90, 1, 0, 0, 0}}},
                                                            push(2.0), {{"op", "spline_tcb"}}})}}}));
}

// Files for the rules of the walk that the first checks left unguarded (FIGURE-12 of the audit
// of 2026-12-01): each is read by checkWalkRules.
static void writeRuleCases(const fs::path& library) {
    const std::string chestOf = std::string("chest:") + kFigureFile + "#chest?";
    const std::string hipBend = std::string("hip:") + kFigureFile + "#hip?rotation/x";
    // A SECOND CHARACTER: one control that drives her head and GATES a corrective of hers that is
    // NOT ZERO AT REST (a ramp over the hip's bend: 1 at 0 degrees, 0 from 90).
    writeModifier(library, "Second", "Second Character", "Second Character", -1,
                  json::array({drives("Second Character", valueOf("Second", "Second Head", "Second Head"), 1.0),
                               drives("Second Character", valueOf("Second", "Rest Corrective", "Rest Corrective"), 1.0,
                                      "mult")}));
    // Her head's formulas also write to a bone's translation, rotation, end point and
    // orientation: outputs that are no channels of the walk.
    writeModifier(library, "Second", "Second Head", "Second Head", 4,
                  json::array({drives("Second Head", chestOf + "translation/x", 5.0),
                               drives("Second Head", chestOf + "rotation/x", 5.0),
                               drives("Second Head", chestOf + "end_point/y", 5.0),
                               drives("Second Head", chestOf + "orientation/z", 5.0)}));
    writeModifier(library, "Second", "Rest Corrective", "Rest Corrective", 2,
                  json::array({{{"output", "Figure:#Rest%20Corrective?value"},
                                {"operations", json::array({push(hipBend),
                                                            {{"op", "push"}, {"val", {0, 1}}},
                                                            {{"op", "push"}, {"val", {90, 0}}},
                                                            push(2.0), {{"op", "spline_linear"}}})}}}));

    // A control that drives a shape of the figure and — by the scope of its output — a morph of
    // ANOTHER figure of the scene.
    writeModifier(library, "Base", "Dresser", "Dresser", -1,
                  json::array({drives("Dresser", valueOf("Base", "Large", "Large"), 1.0),
                               drives("Dresser",
                                      "Lashes%20Figure:/data/Maker/Lashes/Morphs/Maker/Base/Lash%20Length.dsf"
                                      "#Lash%20Length?value",
                                      1.0)}));

    // Two modifiers of ONE file, the first driving the second by id alone (and no file of the
    // figure is named after the second: it is found where the reference stands, or not at all).
    {
        const json limited = {{"id", "value"}, {"value", 0}, {"min", 0}, {"max", 1}, {"clamped", true}};
        writeJson(library / "data/Maker/Figure/Morphs/Maker/Base/Pair.dsf",
                  {{"file_version", "0.6.0.0"},
                   {"modifier_library",
                    json::array({{{"id", "Pair Control"},
                                  {"channel", limited},
                                  {"formulas", json::array({drives("Pair Control", "Figure:#Pair%20Shape?value", 1.0)})}},
                                 {{"id", "Pair Shape"},
                                  {"channel", limited},
                                  {"morph", {{"vertex_count", 8},
                                             {"deltas", {{"count", 1}, {"values", {{6, 1.0, 2.0, 3.0}}}}}}}}})}});
    }

    // A control whose first formula names a shape by id alone — in a file no search finds (the
    // shape "Odd Name" lies in "Odd File") — and whose second reaches a control that names the
    // same shape WITH its file.
    writeModifier(library, "Base", "Settler", "Settler", -1,
                  json::array({drives("Settler", "Figure:#Odd%20Name?value", 1.0),
                               drives("Settler", valueOf("Base", "Settler Two", "Settler Two"), 1.0)}));
    writeModifier(library, "Base", "Settler Two", "Settler Two", -1,
                  json::array({drives("Settler Two", valueOf("Base", "Odd File", "Odd Name"), 1.0)}));
    writeModifier(library, "Base", "Odd File", "Odd Name", 7);
}

// Variants of the base figure: a joint whose id has a space in it (with a corrective it drives),
// a skeleton listed children first, and a geometry with no material zones and a UV set.
static void writeVariantFigures(const fs::path& library) {
    // A figure with a joint whose id has a space in it, and a corrective of its own pack that the
    // joint drives: the driver's url spells the id percent-encoded.
    json spaced = baseFigure();
    spaced["node_library"].push_back(bone("Left Arm", "bone", "chest", 85));
    // (… and skin of its own: one vertex, the reference to the joint percent-encoded.)
    spaced["modifier_library"][0]["skin"]["joints"].push_back(
        {{"id", "Left Arm"}, {"node", "#Left%20Arm"}, {"node_weights", {{"count", 1}, {"values", {{4, 1.0}}}}}});
    writeJson(library / "data/Maker/Spaced/Spaced.dsf", spaced);
    writeJson(library / "data/Maker/Spaced/Morphs/Maker/Base Correctives/Arm Corrective.dsf",
              {{"file_version", "0.6.0.0"},
               {"modifier_library",
                json::array({{{"id", "Arm Corrective"},
                              {"channel", {{"id", "value"}, {"value", 0}, {"min", 0}, {"max", 1}, {"clamped", true}}},
                              {"morph", {{"vertex_count", 8}, {"deltas", {{"count", 1}, {"values", {{2, 1.0, 2.0, 3.0}}}}}}},
                              {"formulas",
                               json::array({{{"output", "Figure:#Arm%20Corrective?value"},
                                             {"operations",
                                              json::array({push("Left%20Arm:/data/Maker/Spaced/Spaced.dsf#Left%20Arm?rotation/x"),
                                                           push(0.01), kMult})}}})}}})}});

    // The base figure again, its skeleton listed CHILDREN FIRST.
    json unordered = baseFigure();
    unordered["node_library"] = json::array({bone("chest", "bone", "hip", 80), bone("hip", "bone", "Figure", 50),
                                             bone("Figure", "figure", "", 0)});
    writeJson(library / "data/Maker/Unordered/Unordered.dsf", unordered);

    // The base figure once more, its geometry listing NO material zones (every face is then one
    // unnamed zone), and mapped: a UV per vertex, u from 0.1 to 0.8.
    json untagged = baseFigure();
    untagged["geometry_library"][0].erase("polygon_material_groups");
    untagged["geometry_library"][0]["default_uv_set"] = "/data/Maker/Untagged/UV/Layout.dsf#Layout";
    writeJson(library / "data/Maker/Untagged/Untagged.dsf", untagged);
    json uvs = json::array();
    for (int v = 0; v < 8; ++v) {
        uvs.push_back({0.1 + 0.1 * v, 0.25});
    }
    writeJson(library / "data/Maker/Untagged/UV/Layout.dsf",
              {{"file_version", "0.6.0.0"},
               {"uv_set_library", json::array({{{"id", "Layout"},
                                                {"vertex_count", 8},
                                                {"uvs", {{"count", 8}, {"values", uvs}}}}})}});

    // And one whose skin binding states a vertex count no mesh has (the weights are the eight
    // the base figure has).
    json overcounted = baseFigure();
    overcounted["modifier_library"][0]["skin"]["vertex_count"] = 2000000000;
    writeJson(library / "data/Maker/Overcounted/Overcounted.dsf", overcounted);

    // THE OLDEST GENERATIONS' SKIN: no general weight map, but three per-axis maps a joint. The
    // hip holds every vertex (vertex 4 by a fifth on each axis), the chest vertex 4 alone: 0.9,
    // 0.6 and 0.3 on its three axes, a mean of 0.6 — three quarters of that vertex.
    json perAxis = baseFigure();
    {
        json all = json::array();
        for (int v = 0; v < 8; ++v) {
            all.push_back({v, v == 4 ? 0.2 : 1.0});
        }
        const auto maps = [](const json& x, const json& y, const json& z) {
            return json{{"x", {{"count", x.size()}, {"values", x}}},
                        {"y", {{"count", y.size()}, {"values", y}}},
                        {"z", {{"count", z.size()}, {"values", z}}}};
        };
        perAxis["modifier_library"][0]["skin"]["joints"] = json::array(
            {{{"id", "hip"}, {"node", "#hip"}, {"local_weights", maps(all, all, all)},
              {"scale_weights", {{"count", 0}, {"values", json::array()}}}},
             {{"id", "chest"}, {"node", "#chest"},
              {"local_weights", maps(json::array({{4, 0.9}}), json::array({{4, 0.6}}), json::array({{4, 0.3}}))}}});
    }
    writeJson(library / "data/Maker/Per Axis/Per Axis.dsf", perAxis);

    // A figure whose chest states its range of motion: x within -10 to 20, y LOCKED (whatever
    // range it also states), z with a range and no "use limits".
    json limited = baseFigure();
    limited["node_library"][2]["rotation"] = json::array(
        {{{"id", "y"}, {"min", -5}, {"max", 5}, {"clamped", true}, {"locked", true}},
         {{"id", "x"}, {"min", -10}, {"max", 20}, {"clamped", true}},
         {{"id", "z"}, {"min", -1}, {"max", 1}, {"clamped", false}}});
    writeJson(library / "data/Maker/Limited/Limited.dsf", limited);

    // A POINT RELEASE of the base figure: the same cage, in a file whose name differs from the
    // base figure's by its number alone, in a folder of its own that has no corrective pack —
    // and that is listed BEFORE the base figure's.
    json successor = baseFigure();
    successor["asset_info"]["id"] = "/data/Maker/Deluxe/Figure%202.dsf";
    writeJson(library / "data/Maker/Deluxe/Figure 2.dsf", successor);
}

// The whole synthetic library under @p library (a content root: it holds "data").
void writeLibrary(const fs::path& library) {
    writeJson(library / "data/Maker/Figure/Figure.dsf", baseFigure());
    writeCharacter(library);
    writeControlsAndShapes(library);
    writeFollower(library);
    writeShaderFile(library);
    writeCorrectivePack(library);
    writeVariantFigures(library);
    writeRuleCases(library);
}

// The presets more than one check reads (each check writes the ones that are its own).
void writeSharedPresets(const fs::path& presets) {
    // The base figure with nothing dialed: every corrective check reads what the pack comes to.
    writeJson(presets / "Plain.duf", preset(json::array({figureNode()}), json::array()));
}

} // namespace figurecheck
