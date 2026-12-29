// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_figure.cpp
 * @brief The native figure importer's guard and its report tool (target PoseStudioFigureCheck).
 *
 * Two uses, both through the REAL importer (FigureImporter::load — Qt-free, no Vulkan device):
 *
 *   PoseStudioFigureCheck
 *       The CTest guard (figure-shape-check): writes a tiny synthetic content library into a
 *       folder of its own under the OS temp folder — a base figure, shape morphs, controls, a
 *       follower, scenes of several figures, compressed files, damaged ones — and checks what
 *       each character preset comes out as (and what the model step, figuremodel, makes of it),
 *       one function a rule (the check… functions; runChecks lists them). The real thing is vendor
 *       content and lives outside the repository; the rules that turn "a preset dials a control"
 *       into "the cage has this shape" and "this zone has that material" are tested here on files
 *       written for the purpose. Exit code = the number of failed checks.
 *
 *   PoseStudioFigureCheck --report <preset> [content root …]
 *       Imports a real preset and prints what came of it: the shape morphs that were applied and
 *       the ones that could not be, the skeleton, and per material zone its vertices and the maps
 *       its material names. Two reports of one preset from two builds are compared with `diff`:
 *       that is how a change to the importer is checked against a whole content library.
 *       With no content root given, the folder above the preset that contains "data" is used.
 *       POSESTUDIO_MORPH_TRACE=1 adds the walk itself (which dial drives what) on stderr.
 *
 *   PoseStudioFigureCheck --dump <preset> [content root …]
 *       The same import printed WHOLE — every material field, every bone's frame and limits, every
 *       corrective's formulas, a hash of each zone's vertices. For proving a change neutral: two
 *       dumps that compare equal are two imports a caller cannot tell apart.
 *
 * Three files: this one (the checks and main), library.{h,cpp} (the synthetic content library
 * and the JSON builders the checks compose their own presets from) and report.{h,cpp} (the two
 * printing modes).
 */

#include "figureimporter.h"
#include "followeraddons.h" // the wearable's smooth follow, asked directly
#include "wearablecover.h" // THE COVER, asked directly
#include "figuremodel.h" // the model step: the unit scale, the floor
#include "figurescope.h" // what kind of figure file a file is (a wearable, strand-based hair)
#include "figureutils.h" // … and the reference parser
#include "uriresolver.h" // the reference checks ask the resolver itself

#include "library.h" // the synthetic content library, and the builders the checks reuse
#include "report.h"  // --report, --dump

#include "checktool.h"

#include <nlohmann/json.hpp>

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <initializer_list>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

using namespace figurecheck; // (fs, json, the library's builders)
using checktool::check;

// ------------------------------------------------------------------------------------------------

// Imports @p presetPath with @p library as its one content root. An import that THROWS is a
// failed check of its own — unless the caller takes the reason in @p error and folds it into
// the check it makes: a check that asserts an ABSENCE ("nothing was applied", "no such
// corrective") passes on the empty figure a failed import leaves, and used to.
pose::FigureData load(const fs::path& library, const fs::path& presetPath, std::string* error = nullptr) {
    try {
        return pose::FigureImporter().load(presetPath.string(), {library.string()});
    } catch (const std::exception& e) {
        if (error) {
            *error = e.what();
        } else {
            check(false, presetPath.filename().string() + " imports (" + e.what() + ")");
        }
        return {};
    }
}

// Whether a morph was applied at all, and the weight it was applied at (0 when it was not).
bool wasApplied(const pose::FigureData& fig, const std::string& id) {
    return std::any_of(fig.shape.applied.begin(), fig.shape.applied.end(),
                       [&](const pose::ShapeReport::Morph& m) { return m.id == id; });
}
double applied(const pose::FigureData& fig, const std::string& id) {
    for (const pose::ShapeReport::Morph& m : fig.shape.applied) {
        if (m.id == id) {
            return static_cast<double>(m.weight);
        }
    }
    return 0.0;
}

bool about(double a, double b) {
    return std::abs(a - b) < 1e-4;
}

bool missingMentions(const pose::FigureData& fig, const std::string& text) {
    return std::any_of(fig.shape.missing.begin(), fig.shape.missing.end(),
                       [&](const std::string& m) { return m.find(text) != std::string::npos; });
}

const pose::FigureMesh* zone(const pose::FigureData& fig, const std::string& name) {
    for (const pose::FigureMesh& m : fig.meshes) {
        if (m.materialZone == name) {
            return &m;
        }
    }
    return nullptr;
}

const pose::PoseCorrective* corrective(const pose::FigureData& fig, const std::string& id) {
    for (const pose::PoseCorrective& c : fig.correctives) {
        if (c.id == id) {
            return &c;
        }
    }
    return nullptr;
}

// A corrective's folded gate (what its driven weight is multiplied by); -1 where the figure has no
// such corrective.
double gateOf(const pose::FigureData& fig, const std::string& id) {
    const pose::PoseCorrective* c = corrective(fig, id);
    return c ? static_cast<double>(c->gateScale) : -1.0;
}

const pose::FigureBone* boneNamed(const pose::FigureData& fig, const std::string& name) {
    for (const pose::FigureBone& b : fig.bones) {
        if (b.name == name) {
            return &b;
        }
    }
    return nullptr;
}

// True when @p fig's report of what was LEFT OUT names @p id with the reason @p why.
bool leftOut(const pose::FigureData& fig, const std::string& id, const std::string& why) {
    return std::any_of(fig.skipped.begin(), fig.skipped.end(), [&](const std::string& s) {
        return s.find(id) != std::string::npos && s.find(why) != std::string::npos;
    });
}

// ================================================================================================
// The checks: one function a rule, each on presets it writes itself (and on the library's)
// ================================================================================================

// --- 1. A character is ONE dial that drives several shapes ---------------------------------------
void checkOneDialDrivesSeveralShapes(const fs::path& library, const fs::path& presets) {
    writeJson(presets / "Some Character.duf",
              preset(json::array({figureNode()}),
                     json::array({dial(character, "Some Character", "Some Character-0x1a", 1.0)})));
    const pose::FigureData fig = load(library, presets / "Some Character.duf");
    check(about(applied(fig, "Some Character Head"), 1.0),
          "a control whose id has a space in it is found: the head it drives is applied");
    check(about(applied(fig, "Some Character Body"), 1.0), "… and the body");
    check(about(applied(fig, "XTFeet"), 1.0), "… and the feet");
    check(about(applied(fig, "Toes"), 0.5),
          "a morph driven by id alone (no file in the reference) is found by its file's name");
    check(!wasApplied(fig, "Corrective"),
          "a pose corrective the control only GATES (the mult stage) is not added to the shape");
    check(!wasApplied(fig, "Navel"),
          "a morph driven below its range is held at its limit: not applied the other way round");
    const pose::FigureBone* chest = boneNamed(fig, "chest");
    check(chest && about(chest->origin.y, 83.0),
          "the joint a shape moves follows it (a morph whose id has a space in it included)");
    check(about(fig.figureScale, 0.9), "the height the body sets is the figure's scale");
    check(fig.shape.missing.empty(), "nothing is reported missing");
    check(fig.shape.jointsMoved == 1, "one joint is reported moved");
}

// --- 2. Dialed AND driven: limited, not doubled --------------------------------------------------
void checkDialedAndDrivenIsLimited(const fs::path& library, const fs::path& presets) {
    writeJson(presets / "Dialed Twice.duf",
              preset(json::array({figureNode()}),
                     json::array({dial(character, "Some Character", "Some Character-0x1a", 1.0),
                                  dial(character, "Some Character Body", "Some Character Body", 1.0),
                                  dial("Base", "Navel", "Navel", 1.0)})));
    const pose::FigureData fig = load(library, presets / "Dialed Twice.duf");
    check(about(applied(fig, "Some Character Body"), 1.0),
          "a body dialed at 1 AND driven by 1 is applied at its limit, 1 — not at 2");
    check(!wasApplied(fig, "Navel"),
          "a navel dialed at 1 that the head takes off again (-1) is off");
}

// --- 3. Splines ----------------------------------------------------------------------------------
void checkSplines(const fs::path& library, const fs::path& presets) {
    writeJson(presets / "Larger.duf",
              preset(json::array({figureNode()}), json::array({dial("Base", "Size", "Size", 0.5)})));
    const pose::FigureData larger = load(library, presets / "Larger.duf");
    check(about(applied(larger, "Large"), 0.5) && !wasApplied(larger, "Small"),
          "a control above zero drives its upper morph through the spline, and not the lower");
    writeJson(presets / "Smaller.duf",
              preset(json::array({figureNode()}), json::array({dial("Base", "Size", "Size", -0.5)})));
    const pose::FigureData smaller = load(library, presets / "Smaller.duf");
    check(about(applied(smaller, "Small"), 0.5) && !wasApplied(smaller, "Large"),
          "… and below zero the lower, and not the upper");
    writeJson(presets / "Unsized.duf",
              preset(json::array({figureNode()}), json::array({dial("Base", "Size", "Size", 0.0)})));
    const pose::FigureData unsized = load(library, presets / "Unsized.duf");
    check(unsized.shape.applied.empty(), "… and listed at zero, neither (a spline is not its knot count)");
}

// --- 4. A scene of several figures ---------------------------------------------------------------
void checkSceneOfSeveralFigures(const fs::path& library, const fs::path& presets) {
    const json lashes = {{"id", "Lashes Figure"},
                         {"url", "/data/Maker/Lashes/Lashes.dsf#Lashes%20Figure"},
                         {"conform_target", "#Figure"},
                         {"parent", "#Figure"},
                         {"geometries", json::array({{{"id", "Lashes Shape"},
                                                      {"url", "/data/Maker/Lashes/Lashes.dsf#Lashes%20Shape"}}})}};
    json scene = preset(json::array({figureNode(), lashes}),
                        json::array({dial(character, "Some Character", "Some Character-0x1a", 1.0),
                                     {{"id", "Lash Length"},
                                      {"url", "/data/Maker/Lashes/Morphs/Maker/Base/Lash%20Length.dsf#Lash%20Length"},
                                      {"parent", "#Lashes%20Shape"},
                                      {"channel", {{"id", "value"}, {"current_value", 1.0}}}}}));
    // The figure's own "Eye Moisture" extends a base whose id has a space in it and takes its
    // color from that base; the follower's "Eye Moisture", listed after it, is red.
    scene["material_library"] = json::array(
        {{{"id", "Eye Moisture"},
          {"diffuse", {{"channel", {{"id", "diffuse"}, {"type", "float_color"}, {"value", {0.2, 0.4, 0.6}}}}}}}});
    scene["scene"]["materials"] = json::array(
        {{{"id", "Eye Moisture-1"}, {"url", "#Eye%20Moisture"}, {"geometry", "#geometry"}, {"groups", {"Eye Moisture"}}},
         {{"id", "Eye Moisture-2"},
          {"geometry", "#Lashes%20Shape"},
          {"groups", {"Eye Moisture"}},
          {"diffuse", {{"channel", {{"id", "diffuse"}, {"type", "float_color"}, {"current_value", {1.0, 0.0, 0.0}}}}}}}});
    writeJson(presets / "With Lashes.duf", scene);
    const pose::FigureData fig = load(library, presets / "With Lashes.duf");
    check(about(applied(fig, "Some Character Head"), 1.0), "in a scene of two figures the character keeps her dials");
    check(!wasApplied(fig, "Lash Length") && !missingMentions(fig, "Lash Length"),
          "… and is not given her follower's: its morph is neither applied to her nor reported");
    const pose::FigureMesh* moisture = zone(fig, "Eye Moisture");
    check(moisture && about(moisture->material.baseColor.r, 0.2) && about(moisture->material.baseColor.b, 0.6),
          "her zone keeps HER material where the follower has a zone of the same name — and a "
          "material base whose id has a space in it is found");
}

// --- A skin's two specular lobes, as each of the two skin shaders says them ----------------------
// Both shaders describe skin as a broad lobe with a little of a tight one over it. The older one
// gives lobe 2 a roughness of its own and its ratio is LOBE 1's share; the newer one gives lobe 2
// as a multiplier on lobe 1's roughness, has one more multiplier on both, and its ratio is LOBE
// 2's share. The same skin said either way must import alike: read the older way, a skin of the
// newer shader had most of its specular on the tight lobe and looked wet.
void checkSkinLobes(const fs::path& library, const fs::path& presets) {
    const auto shaderChannels = [](std::initializer_list<std::pair<const char*, double>> values) {
        json channels = json::array();
        for (const auto& [id, value] : values) {
            channels.push_back({{"channel", {{"id", id}, {"type", "float"}, {"current_value", value}}}});
        }
        return json::array({{{"type", "studio_material_channels"}, {"channels", channels}}});
    };
    json skins = preset(json::array({figureNode()}), json::array());
    skins["scene"]["materials"] = json::array(
        {{{"id", "Skin-1"}, {"geometry", "#geometry"}, {"groups", {"Skin"}},
          {"extra", shaderChannels({{"Dual Lobe Specular Weight", 1.0},
                                    {"Dual Lobe Specular Reflectivity", 0.5},
                                    {"Specular Lobe 1 Roughness", 0.8},
                                    {"Specular Lobe 2 Roughness", 0.4},
                                    {"Dual Lobe Specular Ratio", 0.85}})}},
         {{"id", "Eye-1"}, {"geometry", "#geometry"}, {"groups", {"Eye Moisture"}},
          {"extra", shaderChannels({{"Dual Lobe Specular Weight", 1.0},
                                    {"Dual Lobe Specular Reflectivity", 0.5},
                                    {"Dual Lobe Specular Roughness Mult", 0.8},
                                    {"Specular Lobe 1 Roughness", 1.0},
                                    {"Specular Lobe 2 Roughness Mult", 0.5},
                                    {"Dual Lobe Specular Ratio", 0.15}})}}});
    writeJson(presets / "Two Skins.duf", skins);
    const pose::FigureData   fig = load(library, presets / "Two Skins.duf");
    const pose::FigureMesh*  older = zone(fig, "Skin");
    const pose::FigureMesh*  newer = zone(fig, "Eye Moisture");
    check(older && about(older->material.lobe1Roughness, 0.8) && about(older->material.lobe2Roughness, 0.4) &&
              about(older->material.lobeRatio, 0.85) && about(older->material.roughness, 0.74),
          "the older skin shader's lobes: lobe 2 by its own roughness, the ratio lobe 1's share");
    check(newer && about(newer->material.lobe1Roughness, 0.8) && about(newer->material.lobe2Roughness, 0.4),
          "the newer skin shader's lobes: lobe 2 as a multiplier on lobe 1, and the multiplier on both");
    check(newer && about(newer->material.lobeRatio, 0.85) && about(newer->material.roughness, 0.74),
          "… and its ratio is lobe 2's share: the same skin said either way imports alike, mostly the broad lobe" +
              (newer ? " (lobe 1's share " + std::to_string(newer->material.lobeRatio) + ", roughness " +
                           std::to_string(newer->material.roughness) + ")"
                     : std::string()));
}

// --- 5. A control the preset carries in its own modifier_library ---------------------------------
void checkControlInThePreset(const fs::path& library, const fs::path& presets) {
    json embedded = preset(json::array({figureNode()}),
                           json::array({{{"id", "Embedded Control-1"},
                                         {"url", "#Embedded%20Control"},
                                         {"parent", "#Figure"},
                                         {"channel", {{"id", "value"}, {"current_value", 1.0}}}}}));
    embedded["modifier_library"] = json::array(
        {{{"id", "Embedded Control"},
          {"channel", {{"id", "value"}, {"value", 0}, {"min", 0}, {"max", 1}, {"clamped", true}}},
          {"formulas", json::array({drives("Embedded Control",
                                           valueOf(character, "Some Character Body", "Some Character Body"), 1.0)})}}});
    writeJson(presets / "Embedded Control.duf", embedded);
    const pose::FigureData fig = load(library, presets / "Embedded Control.duf");
    check(about(applied(fig, "Some Character Body"), 1.0),
          "a control defined in the preset itself drives the morph it names");
}

// --- 6. What cannot be applied is said -----------------------------------------------------------
void checkWhatCannotBeAppliedIsSaid(const fs::path& library, const fs::path& presets) {
    writeJson(presets / "Missing.duf",
              preset(json::array({figureNode()}),
                     json::array({dial("Gone", "Gone", "Gone", 1.0),
                                  dial("Base", "Other Geometry", "Other Geometry", 1.0)})));
    const pose::FigureData fig = load(library, presets / "Missing.duf");
    check(fig.shape.applied.empty(), "a morph whose file is gone, and one made for another geometry, are not applied");
    check(missingMentions(fig, "Gone: file not found"), "… the first is reported with its file");
    check(missingMentions(fig, "Other Geometry: made for another geometry"), "… the second with its vertex count");
}

// --- 7. A character saved with a prop embedded in the scene file ---------------------------------
void checkEmbeddedProp(const fs::path& library, const fs::path& presets) {
    json withProp = preset(json::array({figureNode(),
                                        {{"id", "Prop"},
                                         {"url", "#Prop"},
                                         {"parent", "#Figure"},
                                         {"geometries", json::array({{{"id", "Prop Shape-1"}, {"url", "#Prop%20Shape"}}})}}}),
                           json::array({dial(character, "Some Character", "Some Character-0x1a", 1.0)}));
    withProp["geometry_library"] = json::array(
        {{{"id", "Prop Shape"},
          {"vertices", {{"count", 3}, {"values", {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}}}},
          {"polygon_material_groups", {{"count", 1}, {"values", {"Prop"}}}},
          {"polylist", {{"count", 1}, {"values", {{0, 0, 0, 1, 2}}}}}}});
    withProp["node_library"] = json::array({bone("Prop", "node", "", 0)});
    writeJson(presets / "With Prop.duf", withProp);
    std::string error;
    const pose::FigureData fig = load(library, presets / "With Prop.duf", &error);
    check(zone(fig, "Skin") != nullptr && zone(fig, "Prop") == nullptr && fig.bones.size() == 3,
          "a character whose file embeds a prop's geometry imports as the character, not the prop" +
              (error.empty() ? std::string() : " (" + error + ")"));
    check(about(applied(fig, "Some Character Head"), 1.0), "… with her shape");
}

// --- 8. A wearable saved "to be added": the selected figure is a placeholder ---------------------
void checkWearableAfterPlaceholder(const fs::path& library, const fs::path& presets) {
    const json placeholder = {{"id", "Figure"},
                              {"url", "name://@selection/Figure:"},
                              {"geometries", json::array({{{"id", "geometry"}, {"url", "name://@selection#geometries/Figure:"}}})}};
    const json lashes = {{"id", "Lashes Figure"},
                         {"url", "/data/Maker/Lashes/Lashes.dsf#Lashes%20Figure"},
                         {"conform_target", "name://@selection:"},
                         {"parent", "#Figure"},
                         {"geometries", json::array({{{"id", "Lashes Shape"},
                                                      {"url", "/data/Maker/Lashes/Lashes.dsf#Lashes%20Shape"}}})}};
    writeJson(presets / "Added Lashes.duf", preset(json::array({placeholder, lashes}), json::array()));
    std::string error;
    const pose::FigureData fig = load(library, presets / "Added Lashes.duf", &error);
    check(fig.meshes.size() == 1 && zone(fig, "Eye Moisture") != nullptr && boneNamed(fig, "lash") != nullptr,
          "a wearable listed after a placeholder for the selected figure imports as itself" +
              (error.empty() ? std::string() : " (" + error + ")"));
    const pose::FigureBone* lash = boneNamed(fig, "lash");
    check(lash && lash->parent >= 0 && fig.bones[static_cast<std::size_t>(lash->parent)].name == "Lashes Figure",
          "… and a bone under a root node whose id has a space in it keeps its parent");
}

// --- 9. A morph file that is not well typed costs that morph, never the figure -------------------
void checkBrokenMorphFile(const fs::path& library, const fs::path& presets) {
    writeJson(presets / "Broken.duf",
              preset(json::array({figureNode()}), json::array({dial("Base", "Broken", "Broken", 1.0)})));
    std::string error;
    const pose::FigureData fig = load(library, presets / "Broken.duf", &error);
    check(zone(fig, "Skin") != nullptr,
          "a morph file with a wrongly typed delta and entries that are no formulas does not fail the import" +
              (error.empty() ? std::string() : " (" + error + ")"));
    check(about(applied(fig, "Some Character Body"), 1.0),
          "… the one formula of it that can be read still drives what it names");
    check(!wasApplied(fig, "Broken") && missingMentions(fig, "Broken: its deltas could not be read"),
          "… and the morph itself is left out, and said");
}

// --- 10. A skeleton listed children first comes out parents first --------------------------------
void checkSkeletonParentsFirst(const fs::path& library, const fs::path& /*presets*/) {
    std::string error;
    const pose::FigureData fig = load(library, library / "data/Maker/Unordered/Unordered.dsf", &error);
    bool parentsFirst = fig.bones.size() == 3;
    for (std::size_t i = 0; i < fig.bones.size(); ++i) {
        parentsFirst = parentsFirst && fig.bones[i].parent < static_cast<int>(i);
    }
    check(parentsFirst, "every bone's parent has a lower index than the bone (the engine's contract)" +
                            (error.empty() ? std::string() : " (" + error + ")"));
    const pose::FigureBone* chest = boneNamed(fig, "chest");
    const pose::FigureBone* hip = boneNamed(fig, "hip");
    check(chest && hip && chest->parent >= 0 && fig.bones[static_cast<std::size_t>(chest->parent)].name == "hip" &&
              hip->parent >= 0 && fig.bones[static_cast<std::size_t>(hip->parent)].name == "Figure",
          "… and each keeps the parent its file names");
}

// --- 11. A corrective's gate reads what the PRESET set its switch to -----------------------------
void checkGateReadsThePreset(const fs::path& library, const fs::path& presets) {
    const pose::FigureData plain = load(library, presets / "Plain.duf");
    check(about(gateOf(plain, "Gated Corrective"), 1.0),
          "a corrective behind a switch that is on by default (a boolean channel) is live");
    writeJson(presets / "Correctives Off.duf",
              preset(json::array({figureNode()}),
                     json::array({dial("Base", "Correctives On", "Correctives On", 0.0)})));
    const pose::FigureData off = load(library, presets / "Correctives Off.duf");
    check(corrective(off, "Gated Corrective") == nullptr,
          "… and dropped where the preset switches it OFF: the dial at zero, not the file's default");
}

// --- 12. A driven morph that is nowhere is reported — not found in its driver's file -------------
void checkDrivenMorphNowhere(const fs::path& library, const fs::path& presets) {
    writeJson(presets / "Lone Head.duf",
              preset(json::array({figureNode()}), json::array({dial("Base", "Lone Head", "Lone Head", 1.0)})));
    const pose::FigureData fig = load(library, presets / "Lone Head.duf");
    check(about(applied(fig, "Lone Head"), 1.0) && fig.shape.applied.size() == 1,
          "a head that drives a morph no file defines is applied once, and nothing else is");
    check(!wasApplied(fig, "Nowhere") && missingMentions(fig, "Nowhere: named by id alone"),
          "… the missing morph is reported, and not baked from the head's own deltas");
}

// --- 13. A scene entry that carries no value is no dial ------------------------------------------
void checkEntryWithoutValueIsNoDial(const fs::path& library, const fs::path& presets) {
    const json limitsOnly = {{"id", "Default On"},
                             {"url", std::string(kMorphs) + "/Base/Default%20On.dsf#Default%20On"},
                             {"parent", "#Figure"},
                             {"channel", {{"id", "value"}, {"min", -2}, {"max", 2}}}};
    writeJson(presets / "Limits Only.duf", preset(json::array({figureNode()}), json::array({limitsOnly})));
    const pose::FigureData fig = load(library, presets / "Limits Only.duf");
    check(about(applied(fig, "Default On"), 1.0),
          "a channel the scene lists with new limits and no value keeps its file's default (1), not 0");
}

// --- 14. A material's base in ANOTHER file is not shadowed by a same-named one of the preset -----
void checkCrossFileMaterialBase(const fs::path& library, const fs::path& presets) {
    json shadowed = preset(json::array({figureNode()}), json::array());
    shadowed["material_library"] = json::array(
        {{{"id", "Skin Base"},
          {"diffuse", {{"channel", {{"id", "diffuse"}, {"type", "float_color"}, {"value", {0.1, 0.9, 0.1}}}}}}}});
    shadowed["scene"]["materials"] = json::array(
        {{{"id", "Skin-1"},
          {"url", "/data/Maker/Shaders/Shader.dsf#Skin%20Base"},
          {"geometry", "#geometry"},
          {"groups", {"Skin"}}}});
    writeJson(presets / "Shadowed.duf", shadowed);
    const pose::FigureData fig = load(library, presets / "Shadowed.duf");
    const pose::FigureMesh* skin = zone(fig, "Skin");
    check(skin && about(skin->material.baseColor.r, 0.9) && about(skin->material.baseColor.g, 0.1),
          "a material that extends a base of another file gets THAT base, whatever the preset's own "
          "material_library calls its entries");
}

// --- 15. A geometry that lists no material zones keeps its UVs -----------------------------------
void checkUntaggedGeometryKeepsUvs(const fs::path& library, const fs::path& /*presets*/) {
    std::string error;
    const pose::FigureData fig = load(library, library / "data/Maker/Untagged/Untagged.dsf", &error);
    bool mapped = fig.meshes.size() == 1 && !fig.meshes[0].vertices.empty();
    if (mapped) {
        // Every corner's u lies between the layout's 0.1 and 0.8, and v is the flipped 0.25:
        // read through no set at all, every vertex sat at (0, 1).
        for (const pose::Vertex& v : fig.meshes[0].vertices) {
            mapped = mapped && v.uv.x > 0.09f && v.uv.x < 0.81f && about(v.uv.y, 0.75);
        }
    }
    check(mapped, "a geometry with no material zones is one zone, read through its default UV set" +
                      (error.empty() ? std::string() : " (" + error + ")"));
}

// --- 16. A corrective made for another geometry is refused, and said -----------------------------
void checkForeignCorrectiveRefused(const fs::path& library, const fs::path& presets) {
    const pose::FigureData plain = load(library, presets / "Plain.duf");
    const bool said = std::any_of(plain.skipped.begin(), plain.skipped.end(), [](const std::string& s) {
        return s.find("Foreign Corrective") != std::string::npos &&
               s.find("made for another geometry (99 vertices, this one has 8)") != std::string::npos;
    });
    check(corrective(plain, "Foreign Corrective") == nullptr && said &&
              corrective(plain, "Gated Corrective") != nullptr,
          "a corrective whose morph was made for another geometry is left out and reported; its "
          "neighbour in the pack is carried");
}

// --- 17. A corrective's weight DIVIDED by a dial: the gate "push <dial>, inv" --------------------
void checkGateDividedByDial(const fs::path& library, const fs::path& presets) {
    const pose::FigureData plain = load(library, presets / "Plain.duf");
    check(about(gateOf(plain, "Divided Corrective"), 0.5),
          "a corrective gated by 'push <dial>, inv' is DIVIDED by the dial: its default of 2 gives a half");
    writeJson(presets / "Fit Four.duf",
              preset(json::array({figureNode()}), json::array({dial("Base", "Fit", "Fit", 4.0)})));
    check(about(gateOf(load(library, presets / "Fit Four.duf"), "Divided Corrective"), 0.25),
          "… and the dial at 4 a quarter (read without the inv, it was multiplied by 4)");
    writeJson(presets / "Fit Zero.duf",
              preset(json::array({figureNode()}), json::array({dial("Base", "Fit", "Fit", 0.0)})));
    check(corrective(load(library, presets / "Fit Zero.duf"), "Divided Corrective") == nullptr,
          "… and a divisor of 0 switches the corrective off: the reciprocal of 0 reads 0");
}

// --- 18. The walk's inv, neg and step spline; an operation nobody knows --------------------------
void checkWalkVocabulary(const fs::path& library, const fs::path& presets) {
    writeJson(presets / "Ratio.duf",
              preset(json::array({figureNode()}), json::array({dial("Base", "Ratio", "Ratio", 4.0)})));
    const pose::FigureData fig = load(library, presets / "Ratio.duf");
    check(about(applied(fig, "Reciprocal"), 0.25), "a control's 'inv' is the reciprocal: a dial of 4 drives a quarter");
    check(about(applied(fig, "Negated"), -4.0), "… and its 'neg' the negative: -4");
    check(!wasApplied(fig, "Stepped"),
          "a spline_constant holds its earlier knot between two knots: 0 at 4 of 8, not the curve's half");
    check(!wasApplied(fig, "Mystery") && missingMentions(fig, "Mystery: a formula that drives it uses an "
                                                              "operation this importer does not know (frobnicate)"),
          "a formula with an operation outside the vocabulary is not run: what it drives is left alone, and said");
}

// --- 19. A corrective whose driver cannot be read or said is refused whole -----------------------
void checkUnreadableCorrectiveRefused(const fs::path& library, const fs::path& presets) {
    const pose::FigureData plain = load(library, presets / "Plain.duf");
    check(corrective(plain, "Odd Corrective") == nullptr &&
              leftOut(plain, "Odd Corrective", "an operation this importer does not know (frobnicate)"),
          "a corrective whose driver uses an unknown operation is left out and reported, not carried without it");
    check(corrective(plain, "Inverse Corrective") == nullptr &&
              leftOut(plain, "Inverse Corrective", "applies 'inv' to a joint's angle"),
          "… as is one that takes the reciprocal of a joint's angle, which the pose-time program cannot say");
}

// --- 20. A spline_linear driver stays linear at pose time ----------------------------------------
void checkLinearDriverStaysLinear(const fs::path& library, const fs::path& presets) {
    const pose::FigureData plain = load(library, presets / "Plain.duf");
    const auto splineOf = [&](const std::string& id) -> const pose::CorrectiveOp* {
        const pose::PoseCorrective* c = corrective(plain, id);
        if (!c || c->sumFormulas.size() != 1) {
            return nullptr;
        }
        for (const pose::CorrectiveOp& op : c->sumFormulas[0].ops) {
            if (op.kind == pose::CorrectiveOp::Kind::Spline) {
                return &op;
            }
        }
        return nullptr;
    };
    const pose::CorrectiveOp* linear = splineOf("Linear Corrective");
    const pose::CorrectiveOp* smooth = splineOf("Smooth Corrective");
    check(linear && linear->linear && linear->knots.size() == 2 && smooth && !smooth->linear &&
              smooth->knots.size() == 2,
          "a corrective driven through spline_linear is marked linear for the engine; a spline_tcb one is not");
}

// --- 21. A driver joint whose id has a space in it -----------------------------------------------
void checkDriverJointWithSpace(const fs::path& library, const fs::path& /*presets*/) {
    std::string error;
    const pose::FigureData fig = load(library, library / "data/Maker/Spaced/Spaced.dsf", &error);
    const pose::PoseCorrective* arm = corrective(fig, "Arm Corrective");
    check(arm && arm->sumFormulas.size() == 1 && !arm->sumFormulas[0].ops.empty() &&
              arm->sumFormulas[0].ops[0].kind == pose::CorrectiveOp::Kind::PushRotation &&
              arm->sumFormulas[0].ops[0].bone == "Left Arm",
          "a corrective driven by a joint whose id has a space in it is carried, the joint named as the "
          "skeleton names it" + (error.empty() ? std::string() : " (" + error + ")"));
}

// --- 22. A failed import says what KIND of failure it is ------------------------------------------
// The application answers "not a figure" with one message and "content not found" with an offer to
// locate the content folder; it tells them apart by the error's kind, never by words in its text.
void checkFailureKinds(const fs::path& library, const fs::path& presets) {
    enum Failure { None, NotAFigure, ContentNotFound, Other };
    const auto failureOf = [](const fs::path& file, const std::vector<std::string>& roots) {
        try {
            pose::FigureImporter().load(file.string(), roots);
            return None;
        } catch (const pose::FigureImportError& e) {
            return e.kind() == pose::FigureImportError::Kind::NotAFigure ? NotAFigure : ContentNotFound;
        } catch (const std::exception&) {
            return Other;
        }
    };
    writeJson(presets / "A Pose.duf",
              {{"file_version", "0.6.0.0"},
               {"asset_info", {{"type", "preset_pose"}}},
               {"scene", {{"animations", json::array()}}}});
    check(failureOf(presets / "A Pose.duf", {library.string()}) == NotAFigure,
          "a preset that names no figure fails as NOT A FIGURE");
    writeJson(presets / "Rootless.duf", preset(json::array({figureNode()}), json::array()));
    check(failureOf(presets / "Rootless.duf", {library.string()}) == None &&
              failureOf(presets / "Rootless.duf", {}) == ContentNotFound,
          "a figure whose base geometry is under no content root fails as CONTENT NOT FOUND");
    // A file that is no JSON, in a folder whose NAME holds the word the old classification
    // searched the message for — and with no content root at all, which it also took for "missing
    // content": neither kind, so no content folder is asked for.
    const fs::path damaged = library / "Resolved Content" / "Damaged.duf";
    std::error_code ec;
    fs::create_directories(damaged.parent_path(), ec);
    std::ofstream(damaged, std::ios::binary) << "{ \"scene\": this is no JSON";
    check(failureOf(damaged, {}) == Other,
          "a file that cannot be parsed is neither, whatever its folder is called and whatever roots there are");
}

// --- 23. A root-relative reference names a place under a content root, and nothing else ------------
// (A reference with three leading slashes used to become a NETWORK path — "///host/share/…" — and
// the existence probe then went to a machine of the file's choosing. That cannot be observed here
// without a network; what can is the same rule's other half: nothing leaves the root.)
void checkReferencesStayUnderTheRoots(const fs::path& library, const fs::path& /*presets*/) {
    // The content root for this check is the library's "data/Maker" folder; a file lies OUTSIDE
    // it, one level up.
    const fs::path root = library / "data" / "Maker";
    writeJson(library / "data" / "Outside.dsf", {{"file_version", "0.6.0.0"}});
    const pose::UriResolver resolver({root.string()});
    check(resolver.resolve("/Figure/Figure.dsf#geometry").resolved(),
          "a root-relative reference resolves under the content root");
    check(resolver.resolve("///Figure/Figure.dsf").resolved() && resolver.resolve("/\\Figure/Figure.dsf").resolved(),
          "… however many slashes it begins with: it is never a path with a root of its own");
    check(!resolver.resolve("/../Outside.dsf").resolved() && !resolver.resolve("/Figure/../../Outside.dsf").resolved(),
          "a reference that climbs out of the content root with '..' resolves to nothing");
    check(resolver.resolve("/Figure/../Figure/Figure.dsf").resolved(),
          "… and one whose '..' stays inside the root still resolves");
    check(resolver.listFiles("/../../data", ".dsf").empty() && !resolver.listFiles("/Figure/Morphs", ".dsf").empty(),
          "a folder outside the root lists nothing; the figure's own Morphs folder lists its files");
    const fs::path absolute = fs::absolute(library / "data" / "Outside.dsf");
    if (absolute.has_root_name()) { // (a drive path: how a scene saved on the user's machine names its textures)
        check(resolver.resolve("/" + absolute.generic_string()).resolved(),
              "a drive path keeps resolving to that local file");
    }
}

// --- 24. A skin binding's vertex count is never the size of an allocation --------------------------
// (The count sized two arrays as the file states it: two thousand million vertices asked for a
// hundred gigabytes, and the import failed with "bad allocation" — or paged for minutes first.)
void checkSkinVertexCount(const fs::path& library, const fs::path& /*presets*/) {
    std::string error;
    const pose::FigureData fig =
        load(library, library / "data/Maker/Overcounted/Overcounted.dsf", &error);
    bool bound = !fig.meshes.empty();
    for (const pose::FigureMesh& mesh : fig.meshes) {
        bound = bound && !mesh.vertices.empty();
        for (const pose::Vertex& v : mesh.vertices) {
            bound = bound && about(v.weights.x, 1.0) && v.joints.x < fig.bones.size() &&
                    fig.bones[v.joints.x].name == "hip";
        }
    }
    check(bound, "a skin binding that states far more vertices than the mesh has imports, every vertex "
                 "bound as its weights say" + (error.empty() ? std::string() : " (" + error + ")"));
}

// --- 25. A program that pushes nothing is no gate ----------------------------------------------------
// (Evaluated, an empty program came to 0: in the "mult" stage it zeroed its channel and the shape
// went, unreported — while the corrective translator reads the same program as "no gate".)
void checkEmptyProgramIsNoGate(const fs::path& library, const fs::path& presets) {
    writeJson(presets / "Mute Gate.duf",
              preset(json::array({figureNode()}), json::array({dial("Base", "Mute Gate", "Mute Gate", 1.0)})));
    const pose::FigureData fig = load(library, presets / "Mute Gate.duf");
    check(about(applied(fig, "Mute Gate"), 1.0),
          "a shape whose gate is a formula with an empty program is applied as dialed");
}

// --- 26. A point release takes its predecessor's correctives, however its own folder is spelled ------
// (The figure's own folder is no sibling. It was told apart by its SPELLING — the reference's
// against the disk's — and where the two differ by case alone it "matched" itself: same file stem,
// same vertex count, an empty Morphs tree collected, and the search over.)
void checkSiblingBaseCorrectives(const fs::path& library, const fs::path& presets) {
    const std::string file = "/data/Maker/DELUXE/Figure%202.dsf"; // (on disk the folder is "Deluxe")
    writeJson(presets / "Successor.duf",
              preset(json::array({{{"id", "Figure"},
                                   {"url", file + "#Figure"},
                                   {"geometries", json::array({{{"id", "geometry"}, {"url", file + "#geometry"}}})}}}),
                     json::array()));
    std::string error;
    const pose::FigureData fig = load(library, presets / "Successor.duf", &error);
    check(corrective(fig, "Gated Corrective") != nullptr && corrective(fig, "Linear Corrective") != nullptr,
          "a figure with no corrective pack of its own gets the pack of the figure it is a point release "
          "of, also where the preset spells its folder in another case than the disk" +
              (error.empty() ? std::string() : " (" + error + ")"));
}

// --- 27. A colon inside an id is no scope -------------------------------------------------------------
// (A reference's "Name:" scope ends at its first colon — if that colon comes before the path AND
// before the '#'. The second half was missing: "#Some:Channel?value", which has no slash, lost
// "#Some" as a scope and named the channel "Channel".)
void checkColonInAnId() {
    const pose::ChannelRef sameFile = pose::parseChannelRef("#Some:Channel?value");
    check(sameFile.scope.empty() && sameFile.fileUrl == "#Some:Channel" && sameFile.decodedKey == "Some:Channel" &&
              sameFile.property == "value",
          "a same-file reference whose id has a colon in it keeps its whole id, and has no scope");
    const pose::ChannelRef otherFile = pose::parseChannelRef("/data/x.dsf#Some:Channel?value");
    check(otherFile.scope.empty() && otherFile.decodedKey == "Some:Channel",
          "… as one that names its file always did");
    const pose::ChannelRef scoped = pose::parseChannelRef("Figure:#Some%20Channel?value");
    const pose::ChannelRef scopedFile = pose::parseChannelRef("hip:/data/x.dsf#hip?rotation/x");
    check(scoped.scope == "Figure" && scoped.fileUrl == "#Some%20Channel" && scoped.decodedKey == "Some Channel" &&
              scopedFile.scope == "hip" && scopedFile.fileUrl == "/data/x.dsf#hip" &&
              scopedFile.property == "rotation/x",
          "… and a scope before the '#' or before the path is still a scope");
}

// --- 28. A damaged OPTIONAL part leaves the figure importable; a damaged cage says what is wrong ------
void checkDamagedParts(const fs::path& library, const fs::path& /*presets*/) {
    const auto totalIndices = [](const pose::FigureData& fig) {
        std::size_t n = 0;
        for (const pose::FigureMesh& m : fig.meshes) {
            n += m.indices.size();
        }
        return n;
    };
    const std::size_t whole = totalIndices(load(library, library / "data/Maker/Figure/Figure.dsf"));

    // The figure's default UV set: a file that is THERE and cannot be read. (A missing one always
    // left the figure unmapped; this one failed the import.)
    json unmappable = baseFigure();
    unmappable["geometry_library"][0]["default_uv_set"] = "/data/Maker/Unmappable/UV/Layout.dsf#Layout";
    writeJson(library / "data/Maker/Unmappable/Unmappable.dsf", unmappable);
    std::error_code ec;
    fs::create_directories(library / "data/Maker/Unmappable/UV", ec);
    std::ofstream(library / "data/Maker/Unmappable/UV/Layout.dsf", std::ios::binary) << "{ \"uv_set_library\": no JSON";
    std::string error;
    const pose::FigureData unmapped = load(library, library / "data/Maker/Unmappable/Unmappable.dsf", &error);
    check(whole > 0 && totalIndices(unmapped) == whole && leftOut(unmapped, "the default UV set", ""),
          "a figure whose default UV set cannot be read imports unmapped, and says so" +
              (error.empty() ? std::string() : " (" + error + ")"));

    // A zone whose name is no string, and a polygon whose zone index is no number.
    json loose = baseFigure();
    loose["geometry_library"][0]["polygon_material_groups"]["values"] = json::array({"Skin", 7});
    loose["geometry_library"][0]["polylist"]["values"][1][1] = "first";
    writeJson(library / "data/Maker/Loose/Loose.dsf", loose);
    error.clear();
    const pose::FigureData loosely = load(library, library / "data/Maker/Loose/Loose.dsf", &error);
    check(whole > 0 && totalIndices(loosely) == whole && loosely.meshes.size() == 2 && zone(loosely, "Skin") &&
              zone(loosely, "") && zone(loosely, "")->indices.size() * 6 == whole,
          "a zone name that is no string is an unnamed zone, a polygon whose zone index is no number goes to "
          "the first zone: every polygon is still there" + (error.empty() ? std::string() : " (" + error + ")"));

    // The cage itself: failing is right, in the importer's own words.
    json badVertex = baseFigure();
    badVertex["geometry_library"][0]["vertices"]["values"][0][0] = "left";
    writeJson(library / "data/Maker/Bad Vertex/Bad Vertex.dsf", badVertex);
    json badCorner = baseFigure();
    badCorner["geometry_library"][0]["polylist"]["values"][0][2] = "first";
    writeJson(library / "data/Maker/Bad Corner/Bad Corner.dsf", badCorner);
    std::string vertexError;
    std::string cornerError;
    load(library, library / "data/Maker/Bad Vertex/Bad Vertex.dsf", &vertexError);
    load(library, library / "data/Maker/Bad Corner/Bad Corner.dsf", &cornerError);
    check(vertexError.find("figure geometry: malformed vertex entry") != std::string::npos &&
              cornerError.find("figure geometry: a polygon's vertex index is not a number") != std::string::npos,
          "a vertex or a polygon corner that is no number fails the import with a message of the importer's "
          "own (\"" + vertexError + "\"; \"" + cornerError + "\")");
}

// --- 29. Compressed files: how the format is usually stored ------------------------------------------
// (Every file of the checks above is plain JSON; a content library's are mostly gzip.)
void checkCompressedFiles(const fs::path& library, const fs::path& presets) {
    // A shape in a compressed file, dialed by a compressed preset.
    const auto shapeFile = [&](const std::string& id, int vertex) {
        return json{{"file_version", "0.6.0.0"},
                    {"modifier_library",
                     json::array({{{"id", id},
                                   {"channel", {{"id", "value"}, {"value", 0}, {"min", 0}, {"max", 1}, {"clamped", true}}},
                                   {"morph", {{"vertex_count", 8},
                                              {"deltas", {{"count", 1}, {"values", json::array({{vertex, 1.0, 2.0, 3.0}})}}}}}}})}};
    };
    const fs::path base = library / "data/Maker/Figure/Morphs/Maker/Base";
    writeGzipJson(base / "Packed.dsf", shapeFile("Packed", 1));
    // Two more whose trailers state their size WRONG: far too small, and far too large.
    const std::string understatedText = shapeFile("Understated", 2).dump();
    writeGzipJson(base / "Understated.dsf", shapeFile("Understated", 2), 16);
    writeGzipJson(base / "Overstated.dsf", shapeFile("Overstated", 3),
                  static_cast<long long>(understatedText.size()) * 50);
    writeGzipJson(presets / "Packed.duf",
                  preset(json::array({figureNode()}),
                         json::array({dial("Base", "Packed", "Packed", 1.0), dial("Base", "Understated", "Understated", 1.0),
                                      dial("Base", "Overstated", "Overstated", 1.0)})));
    const pose::FigureData fig = load(library, presets / "Packed.duf");
    check(about(applied(fig, "Packed"), 1.0) && fig.shape.missing.empty(),
          "a gzip-compressed preset that dials a shape of a gzip-compressed file imports as the plain files do");
    check(about(applied(fig, "Understated"), 1.0) && about(applied(fig, "Overstated"), 1.0),
          "… also where a file's trailer states its size wrong (too small, too large): the stream is what counts");

    // The character's own preset, compressed byte for byte: the same shape, height and skeleton.
    {
        std::ifstream     plainFile(presets / "Some Character.duf", std::ios::binary);
        const std::string plainText((std::istreambuf_iterator<char>(plainFile)), std::istreambuf_iterator<char>());
        const std::vector<std::uint8_t> packedPreset = gzipOf(plainText);
        std::ofstream(presets / "Some Character Packed.duf", std::ios::binary)
            .write(reinterpret_cast<const char*>(packedPreset.data()), static_cast<std::streamsize>(packedPreset.size()));
        const pose::FigureData asPlain = load(library, presets / "Some Character.duf");
        const pose::FigureData asPacked = load(library, presets / "Some Character Packed.duf");
        bool same = !plainText.empty() && asPlain.shape.applied.size() == asPacked.shape.applied.size() &&
                    !asPlain.shape.applied.empty() && about(asPlain.figureScale, asPacked.figureScale) &&
                    asPlain.bones.size() == asPacked.bones.size() && asPlain.shape.missing == asPacked.shape.missing;
        for (std::size_t i = 0; same && i < asPlain.shape.applied.size(); ++i) {
            same = asPlain.shape.applied[i].id == asPacked.shape.applied[i].id &&
                   about(asPlain.shape.applied[i].weight, asPacked.shape.applied[i].weight);
        }
        for (std::size_t i = 0; same && i < asPlain.bones.size(); ++i) {
            same = about(asPlain.bones[i].origin.y, asPacked.bones[i].origin.y);
        }
        check(same, "the character's preset, compressed, imports as the plain one: the same shapes at the same "
                    "weights, the same height, the same skeleton");
    }

    // The inflater itself: exact, and bounded.
    const std::string text = shapeFile("Packed", 1).dump();
    const std::vector<std::uint8_t> packed = gzipOf(text);
    bool exact = false;
    try {
        const std::vector<std::uint8_t> plain = pose::gunzip(packed.data(), packed.size());
        exact = std::string(plain.begin(), plain.end()) == text;
    } catch (const std::exception&) {
    }
    check(exact, "a gzip stream inflates to exactly the bytes that were compressed");
    const auto refused = [](const std::vector<std::uint8_t>& stream, std::size_t limit, const char* why) {
        try {
            pose::gunzip(stream.data(), stream.size(), limit);
        } catch (const std::exception& e) {
            return std::string(e.what()).find(why) != std::string::npos;
        }
        return false;
    };
    std::vector<std::uint8_t> cut(packed.begin(), packed.begin() + static_cast<std::ptrdiff_t>(packed.size() / 2));
    check(refused(cut, pose::kGunzipMaxBytes, "gunzip:"), "a gzip stream cut off half way is refused");
    // Four megabytes of nothing deflate to a few kilobytes: with a limit of one megabyte the
    // stream is refused — whatever its trailer says (truthfully four megabytes; or sixteen bytes).
    const std::string nothing(std::size_t(4) << 20, ' ');
    const std::vector<std::uint8_t> bomb = gzipOf(nothing);
    const std::vector<std::uint8_t> lyingBomb = gzipOf(nothing, 16);
    bool wholeWithinLimit = false;
    try {
        wholeWithinLimit = pose::gunzip(bomb.data(), bomb.size(), std::size_t(8) << 20).size() == nothing.size() &&
                           pose::gunzip(lyingBomb.data(), lyingBomb.size(), std::size_t(8) << 20).size() == nothing.size();
    } catch (const std::exception&) {
    }
    check(bomb.size() < (std::size_t(64) << 10) && wholeWithinLimit &&
              refused(bomb, std::size_t(1) << 20, "inflates to more than") &&
              refused(lyingBomb, std::size_t(1) << 20, "inflates to more than"),
          "a stream that inflates past the limit is refused, whatever size its trailer states; within the "
          "limit it is read whole");
}

// --- 30. A morph made for another geometry drives nothing ------------------------------------------
// (Its shape was refused — in the bake, after the walk had run the formulas its modifier carries:
// the mesh stayed the base figure's while the skeleton and the height became the other shape's.)
void checkForeignMorphDrivesNothing(const fs::path& library, const fs::path& presets) {
    writeJson(presets / "Foreign Body.duf",
              preset(json::array({figureNode()}), json::array({dial("Base", "Foreign Body", "Foreign Body", 1.0)})));
    const pose::FigureData fig = load(library, presets / "Foreign Body.duf");
    const pose::FigureBone* chest = boneNamed(fig, "chest");
    check(missingMentions(fig, "Foreign Body: made for another geometry (99 vertices, this one has 8)"),
          "a body made for another geometry is left out, and said");
    check(chest && about(chest->origin.y, 80.0) && fig.shape.jointsMoved == 0 && about(fig.figureScale, 1.0),
          "… and so is what its modifier drives: the skeleton and the height stay this figure's");
    check(fig.shape.applied.empty(), "… and the shape it drives is not applied");

    writeJson(presets / "Foreign Control.duf",
              preset(json::array({figureNode()}),
                     json::array({dial("Base", "Foreign Control", "Foreign Control", 1.0)})));
    const pose::FigureData controlled = load(library, presets / "Foreign Control.duf");
    check(about(applied(controlled, "Large"), 1.0) && controlled.shape.missing.empty(),
          "a control that names another vertex count but moves no vertex is still a control: what it drives is applied");
}

// --- 31. Dials that drive themselves; a height that is none ----------------------------------------
// (A loop's values used to stand at whatever the sixteenth round had made of them: 2^16 times
// the dial, baked into the cage, with nothing said.)
void checkLoopsAndHeights(const fs::path& library, const fs::path& presets) {
    const auto dials = [&](const std::string& name, std::initializer_list<const char*> ids) {
        json modifiers = json::array();
        for (const char* id : ids) {
            modifiers.push_back(dial("Base", id, id, 1.0));
        }
        writeJson(presets / (name + ".duf"), preset(json::array({figureNode()}), std::move(modifiers)));
        return load(library, presets / (name + ".duf"));
    };
    const pose::FigureData loop = dials("Loop", {"Loop A"});
    check(about(applied(loop, "Loop A"), 1.0) && !wasApplied(loop, "Loop B") &&
              missingMentions(loop, "did not settle (a channel drives itself): Loop A, Loop B: held at their own dials"),
          "two shapes that drive each other without end are held at their own dials, and named");
    check(about(applied(loop, "Below Loop"), 0.5),
          "… and a shape that only hangs below the loop is driven from there, not held");
    const pose::FigureData echo = dials("Echo", {"Echo"});
    check(about(applied(echo, "Echo"), 1.0) && missingMentions(echo, "did not settle (a channel drives itself): Echo:"),
          "a shape its own formula reads is held at its dial, and named");
    const pose::FigureData burst = dials("Burst", {"Burst A"});
    check(about(applied(burst, "Burst A"), 1.0) && !wasApplied(burst, "Burst B") &&
              missingMentions(burst, "did not settle (a channel drives itself): Burst A, Burst B:"),
          "… also where the loop reaches infinity first (which used to read as \"settled\")");
    const pose::FigureData calm = dials("Calm", {"Calm A"});
    check(about(applied(calm, "Calm A"), 4.0 / 3.0) && about(applied(calm, "Calm B"), 2.0 / 3.0) &&
              calm.shape.missing.empty(),
          "a loop that converges is given the rounds to: its shapes come to the values the formulas agree on");

    const pose::FigureData flat = dials("No Height", {"No Height"});
    check(about(flat.figureScale, 1.0) && missingMentions(flat, "the figure's scale") &&
              missingMentions(flat, "which is no size: left at 1"),
          "dials that take the figure's whole height away leave it its own, and say so");
    const pose::FigureData speck = dials("Speck", {"Speck"});
    check(about(speck.figureScale, 0.05) && missingMentions(speck, "the figure's scale") &&
              missingMentions(speck, "held to 0.05"),
          "… and a height no figure has is held to the least one has");
}

// --- 32. A program that is not well formed reads the same in the walk and in a gate ------------------
// (One formula language, three evaluators: the walk took a missing operand for 0 — a "mult" with
// one operand zeroed it — and gave a spline with no knots its input back; the gate and the engine
// leave the operand and give 0.)
void checkMalformedPrograms(const fs::path& library, const fs::path& presets) {
    writeJson(presets / "Lame.duf",
              preset(json::array({figureNode()}), json::array({dial("Base", "Lame", "Lame", 1.0)})));
    const pose::FigureData fig = load(library, presets / "Lame.duf");
    check(about(applied(fig, "Half Mult"), 1.0) && about(gateOf(fig, "Lame Gate Corrective"), 1.0),
          "an operation short of an operand does nothing — in a shape's formula as in a corrective's gate");
    check(!wasApplied(fig, "Knotless"), "a spline with no knots gives 0, not its input");
}

// --- 33. A corrective's gate that is named by its id alone ------------------------------------------
// (A gate that was not found was remembered as "off" under its bare id — and switched off every
// later corrective behind that id, the one in the switch's own file included: what a figure got
// depended on the order its pack's files were listed in. And such a gate was looked for in the
// file it stood in alone, where the morph walk also looks by file name.)
void checkGatesNamedByIdAlone(const fs::path& library, const fs::path& presets) {
    const pose::FigureData plain = load(library, presets / "Plain.duf");
    check(about(gateOf(plain, "Late Corrective"), 1.0),
          "a corrective behind a switch of its own file is live, whatever an earlier file's gate of the "
          "same name came to");
    check(corrective(plain, "Early Corrective") == nullptr,
          "… and the earlier one, whose switch is in no file that could be found for it, is not");
    check(about(gateOf(plain, "Named Gate Corrective"), 1.0),
          "a gate named by id alone is found in the file of the figure's Morphs folder that is named after it");
    check(about(gateOf(plain, "Current Gate Corrective"), 1.0),
          "a switch whose file states its default as current_value alone reads on in a gate, as the walk reads it");
}

// --- 34. A map named through the image library ------------------------------------------------------
// A channel carries its texture as "image_file" (a path) or as "image": an entry of the
// document's image_library, by index or by "#id" — and an entry may layer several images, a layer
// being a flat color as readily as a file. (The figure's material reader knew the index alone
// and read the entry's first layer only; a hierarchical preset's "…/image" tracks were not read
// at all.)
void checkMapsThroughTheImageLibrary(const fs::path& library, const fs::path& presets) {
    const auto endsWith = [](const std::string& path, const std::string& name) {
        return path.size() >= name.size() && path.compare(path.size() - name.size(), name.size(), name) == 0;
    };
    // (The importer resolves a map's file and never opens it: any bytes will do.)
    for (const char* name : {"skin.png", "eye.png", "plain.png", "lash.png", "lash mask.png"}) {
        const fs::path file = library / "Runtime/Textures/Maker" / name;
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
        std::ofstream(file, std::ios::binary) << "not a picture";
    }
    const std::string textures = "/Runtime/Textures/Maker/";
    const json white = {{"color", {1.0, 1.0, 1.0}}};
    const auto colorChannel = [](json map) {
        json channel = {{"id", "diffuse"}, {"type", "float_color"}, {"current_value", {1.0, 1.0, 1.0}}};
        channel.update(map);
        return json{{"channel", channel}};
    };

    // The figure's own materials: the skin's map named by "#id" (an id with a space in it, an
    // entry whose FIRST layer is a flat color), the eye's by index (the same kind of entry).
    json painted = preset(json::array({figureNode()}), json::array());
    painted["image_library"] = json::array(
        {{{"id", "Skin Paint"}, {"map", json::array({white, {{"url", textures + "skin.png"}}})}},
         {{"id", "Eye Paint"}, {"map", json::array({white, {{"url", textures + "eye.png"}}})}}});
    painted["scene"]["materials"] = json::array(
        {{{"id", "Skin-1"}, {"geometry", "#geometry"}, {"groups", {"Skin"}},
          {"diffuse", colorChannel({{"image", "#Skin%20Paint"}, {"image_file", nullptr}})}},
         {{"id", "Eye-1"}, {"geometry", "#geometry"}, {"groups", {"Eye Moisture"}},
          {"diffuse", colorChannel({{"image", 1}})}}});
    writeJson(presets / "Painted.duf", painted);
    const pose::FigureData fig = load(library, presets / "Painted.duf");
    const pose::FigureMesh* skin = zone(fig, "Skin");
    const pose::FigureMesh* eye = zone(fig, "Eye Moisture");
    check(skin && endsWith(skin->material.diffuseMapPath, "skin.png"),
          "a map named by \"#id\" in the image library is found (the id percent-encoded in the reference)");
    check(eye && endsWith(eye->material.diffuseMapPath, "eye.png"),
          "… and of an entry that layers a flat color over an image, the image is read — by index too");

    // The plain forms still read as they did: a path, and an index whose first layer is the image.
    json plain = preset(json::array({figureNode()}), json::array());
    plain["image_library"] = json::array({{{"id", "Plain"}, {"map", json::array({{{"url", textures + "plain.png"}}})}}});
    plain["scene"]["materials"] = json::array(
        {{{"id", "Skin-1"}, {"geometry", "#geometry"}, {"groups", {"Skin"}},
          {"diffuse", colorChannel({{"image_file", textures + "skin.png"}})}},
         {{"id", "Eye-1"}, {"geometry", "#geometry"}, {"groups", {"Eye Moisture"}},
          {"diffuse", colorChannel({{"image", 0}})}}});
    writeJson(presets / "Plainly Painted.duf", plain);
    const pose::FigureData plainly = load(library, presets / "Plainly Painted.duf");
    check(zone(plainly, "Skin") && endsWith(zone(plainly, "Skin")->material.diffuseMapPath, "skin.png") &&
              zone(plainly, "Eye Moisture") && endsWith(zone(plainly, "Eye Moisture")->material.diffuseMapPath, "plain.png"),
          "a map given as a path, or by the index of a one-layer entry, reads as it always did");

    // A FOLLOWER the preset loads after the figure (the "post-load" block), with a hierarchical
    // material preset of its own: its tracks set the maps — one by "…/image" and "#id" (beside
    // the "…/image_file" track that says null, as such presets write the pair), one by index.
    json lashMaterials = {
        {"file_version", "0.6.0.0"},
        {"asset_info", {{"type", "preset_hierarchical_material"}}},
        {"image_library",
         json::array({{{"id", "Lash Mask"}, {"map", json::array({{{"url", textures + "lash%20mask.png"}}})}},
                      {{"id", "Lash Paint"}, {"map", json::array({white, {{"url", textures + "lash.png"}}})}}})},
        {"scene",
         {{"animations",
           json::array({{{"url", "Lashes%20Figure#materials/Eye%20Moisture:?diffuse/image"},
                         {"keys", json::array({json::array({0, "#Lash%20Paint"})})}},
                        {{"url", "Lashes%20Figure#materials/Eye%20Moisture:?diffuse/image_file"},
                         {"keys", json::array({json::array({0, nullptr})})}},
                        {{"url", "Lashes%20Figure#materials/Eye%20Moisture:?extra/studio_material_channels/channels/"
                                 "Cutout%20Opacity/image"},
                         {"keys", json::array({json::array({0, 0})})}}})}}}};
    writeJson(library / "People/Figure/Materials/Lash Materials.duf", lashMaterials);
    json withLashes = preset(json::array({figureNode()}), json::array());
    // (The block's nesting, a level a line: settings / PostLoadAddons / value / <slot> / value /
    // { AssetFile, Presets / value / <name> / value / PresetFile }. The preset's path is written
    // without its leading slash, as shipping presets write it as often as with.)
    json postLoad;
    postLoad["type"] = "scene_post_load_script";
    json& lashAddon = postLoad["settings"]["PostLoadAddons"]["value"]["Lashes"]["value"];
    lashAddon["AssetFile"] = "/data/Maker/Lashes/Lashes.dsf";
    lashAddon["Presets"]["value"]["Mat"]["value"]["PresetFile"] = "People/Figure/Materials/Lash%20Materials.duf";
    withLashes["scene"]["extra"] = json::array({postLoad});
    writeJson(presets / "Lashes After.duf", withLashes);
    const pose::FigureData lashed = load(library, presets / "Lashes After.duf");
    const pose::FigureMesh* lashes = nullptr;
    for (const pose::FigureMesh& m : lashed.meshes) {
        // (The follower's one quad lies at a height of 90 to 91; the figure's own top face, the
        // other zone of that name, at 100.)
        if (m.materialZone == "Eye Moisture" && !m.vertices.empty() && m.vertices.front().pos.y < 95.0f) {
            lashes = &m;
        }
    }
    check(lashed.meshes.size() == 3 && boneNamed(lashed, "lash") != nullptr,
          "a follower the preset names in its post-load block is loaded and merged: its zone and its bone are the figure's");
    check(lashes && endsWith(lashes->material.diffuseMapPath, "lash.png") &&
              endsWith(lashes->material.opacityMapPath, "lash mask.png"),
          "… and its hierarchical material preset's \"…/image\" tracks give its zone its maps, by \"#id\" and by index");
}

// --- 35. The rules of the walk that nothing held ------------------------------------------------------
void checkWalkRules(const fs::path& library, const fs::path& presets) {
    const auto dialing = [&](const std::string& name, json modifiers, json nodes = json::array()) {
        if (nodes.empty()) {
            nodes.push_back(figureNode());
        }
        writeJson(presets / (name + ".duf"), preset(std::move(nodes), std::move(modifiers)));
        return load(library, presets / (name + ".duf"));
    };

    // A pose-driven formula is the corrective path's — also one that is NOT ZERO AT REST: read
    // by the walk at the bind (the hip unbent), it would be baked into the character at full.
    const pose::FigureData second =
        dialing("Second Character", json::array({dial("Second", "Second Character", "Second Character", 1.0)}));
    check(about(applied(second, "Second Head"), 1.0) && !wasApplied(second, "Rest Corrective") &&
              corrective(second, "Rest Corrective") != nullptr,
          "a corrective that is on at rest is not baked into the shape: it is carried as a corrective");
    // Only "?value" outputs are channels.
    const pose::FigureBone* chest = boneNamed(second, "chest");
    check(second.shape.applied.size() == 1 && second.shape.missing.empty() && second.shape.jointsMoved == 0 &&
              chest && about(chest->origin.y, 80.0),
          "a formula that writes to a bone's translation, rotation, end point or orientation is no channel: "
          "nothing is applied, reported or moved for it");

    // A formula whose output names ANOTHER figure of the scene is not this figure's.
    const json lashes = {{"id", "Lashes Figure"},
                         {"url", "/data/Maker/Lashes/Lashes.dsf#Lashes%20Figure"},
                         {"conform_target", "#Figure"},
                         {"parent", "#Figure"},
                         {"geometries", json::array({{{"id", "Lashes Shape"},
                                                      {"url", "/data/Maker/Lashes/Lashes.dsf#Lashes%20Shape"}}})}};
    const pose::FigureData dressed = dialing("Dressed", json::array({dial("Base", "Dresser", "Dresser", 1.0)}),
                                             json::array({figureNode(), lashes}));
    check(about(applied(dressed, "Large"), 1.0) && !wasApplied(dressed, "Lash Length") &&
              !missingMentions(dressed, "Lash Length"),
          "a control of hers that also drives a morph of ANOTHER figure of the scene drives hers alone: the "
          "other's is neither applied to her nor reported");

    // The scene's own channel block overrides the file's limits.
    json wide = dial("Base", "Default On", "Default On", 1.5);
    wide["channel"]["min"] = -2;
    wide["channel"]["max"] = 2;
    wide["channel"]["clamped"] = true;
    const pose::FigureData widened = dialing("Widened", json::array({wide}));
    check(about(applied(widened, "Default On"), 1.5),
          "a dial the scene gives wider limits than its file is held to the scene's: 1.5, not the file's 1");

    // A channel named by id alone is looked for in the file the reference stands in …
    const pose::FigureData pair = dialing("Pair", json::array({dial("Base", "Pair", "Pair Control", 1.0)}));
    check(about(applied(pair, "Pair Shape"), 1.0) && pair.shape.missing.empty(),
          "a shape driven by id alone from a control of its OWN file is found there (no file is named after it)");
    // … and where that finds nothing, a later reference that names its file settles it.
    const pose::FigureData settled = dialing("Settled", json::array({dial("Base", "Settler", "Settler", 1.0)}));
    check(about(applied(settled, "Odd Name"), 1.0) && settled.shape.missing.empty(),
          "a shape first named by id alone, and found nowhere, is found once a later reference names its file");
}

// --- 36. The skin: a joint named with a space in it, and the per-axis form ---------------------------
void checkSkinForms(const fs::path& library, const fs::path& /*presets*/) {
    // The weight a vertex of @p fig has on the bone @p name: the largest over its vertices.
    const auto mostOn = [](const pose::FigureData& fig, const std::string& name) {
        float most = 0.0f;
        for (const pose::FigureMesh& mesh : fig.meshes) {
            for (const pose::Vertex& v : mesh.vertices) {
                for (int k = 0; k < 4; ++k) {
                    if (v.joints[k] < fig.bones.size() && fig.bones[v.joints[k]].name == name) {
                        most = std::max(most, v.weights[k]);
                    }
                }
            }
        }
        return static_cast<double>(most);
    };
    std::string error;
    const pose::FigureData spaced = load(library, library / "data/Maker/Spaced/Spaced.dsf", &error);
    check(about(mostOn(spaced, "Left Arm"), 0.5) && about(mostOn(spaced, "hip"), 1.0),
          "a skin joint whose node has a space in it binds its vertex: half that joint's, half the hip's" +
              (error.empty() ? std::string() : " (" + error + ")"));
    error.clear();
    const pose::FigureData perAxis = load(library, library / "data/Maker/Per Axis/Per Axis.dsf", &error);
    check(about(mostOn(perAxis, "chest"), 0.75) && about(mostOn(perAxis, "hip"), 1.0),
          "a skin with per-axis weight maps and no general one is bound by their mean: 0.6 against the hip's "
          "0.2 is three quarters of the vertex" + (error.empty() ? std::string() : " (" + error + ")"));
    bool everyVertexBound = !perAxis.meshes.empty();
    for (const pose::FigureMesh& mesh : perAxis.meshes) {
        for (const pose::Vertex& v : mesh.vertices) {
            everyVertexBound = everyVertexBound && about(v.weights.x + v.weights.y + v.weights.z + v.weights.w, 1.0);
        }
    }
    check(everyVertexBound, "… and every vertex of such a figure has weights that sum to one (none imports unskinned)");

    // The joint's range of motion.
    error.clear();
    const pose::FigureData limited = load(library, library / "data/Maker/Limited/Limited.dsf", &error);
    const pose::FigureBone* chest = boneNamed(limited, "chest");
    check(chest && chest->rotationLimited.x && about(chest->rotationMin.x, -10.0) && about(chest->rotationMax.x, 20.0),
          "a rotation channel with limits in use carries its range" + (error.empty() ? std::string() : " (" + error + ")"));
    check(chest && chest->rotationLimited.y && about(chest->rotationMin.y, 0.0) && about(chest->rotationMax.y, 0.0),
          "… a LOCKED one is held at rest, whatever range it also states");
    check(chest && !chest->rotationLimited.z, "… and one whose limits are not in use is free");
}

// --- 37. The model step: world units, the character's height, and the floor --------------------------
void checkModelStep(const fs::path& library, const fs::path& presets) {
    // The lowest and the highest point of a figure's skin (its own units), and of a model's.
    const auto figureExtent = [](const pose::FigureData& fig, float& lowest, float& highest) {
        lowest = 1e9f;
        highest = -1e9f;
        for (const pose::FigureMesh& mesh : fig.meshes) {
            for (const pose::Vertex& v : mesh.vertices) {
                lowest = std::min(lowest, v.pos.y);
                highest = std::max(highest, v.pos.y);
            }
        }
    };
    const auto modelExtent = [](const pose::ModelData& model, float& lowest, float& highest) {
        lowest = 1e9f;
        highest = -1e9f;
        for (const pose::MeshData& mesh : model.meshes) {
            for (const pose::Vertex& v : mesh.vertices) {
                lowest = std::min(lowest, v.pos.y);
                highest = std::max(highest, v.pos.y);
            }
        }
    };
    const auto boneY = [](const pose::ModelData& model, const std::string& name) {
        for (const pose::ModelBone& b : model.bones) {
            if (b.name == name) {
                return static_cast<double>(b.bindGlobal[3].y);
            }
        }
        return -1e9;
    };
    float cmLow = 0.0f, cmHigh = 0.0f, low = 0.0f, high = 0.0f;

    // The base figure: a box 100 cm tall that stands on the floor as its file has it.
    pose::FigureData plain = load(library, presets / "Plain.duf");
    figureExtent(plain, cmLow, cmHigh);
    pose::FigureModelReport report;
    const pose::ModelData   model = pose::toModelData(std::move(plain), &report);
    modelExtent(model, low, high);
    check(model.meshes.size() == 2 && cmHigh > cmLow + 50.0f && about(high - low, (cmHigh - cmLow) * 0.01) &&
              about(boneY(model, "chest") - boneY(model, "hip"), 0.30),
          "a figure's centimetres become world units — a hundredth — mesh and skeleton alike");
    check(about(cmLow, 0.0) && !report.grounded && about(low, 0.0) && about(boneY(model, "hip"), 0.50),
          "a figure that stands on the floor as authored is left where it is");

    // The same figure authored 7 cm off the floor (its skeleton as it was).
    json raised = baseFigure();
    for (auto& vertex : raised["geometry_library"][0]["vertices"]["values"]) {
        vertex[1] = vertex[1].get<double>() + 7.0;
    }
    writeJson(library / "data/Maker/Raised/Raised.dsf", raised);
    std::string error;
    pose::FigureData floating = load(library, library / "data/Maker/Raised/Raised.dsf", &error);
    pose::FigureModelReport raisedReport;
    const pose::ModelData   landed = pose::toModelData(std::move(floating), &raisedReport);
    modelExtent(landed, low, high);
    check(raisedReport.grounded && about(raisedReport.restedAboveFloor, 0.07) && about(low, 0.0),
          "a figure that rests off the floor as authored is put ON it: its lowest point at 0, and the report "
          "says where it stood" + (error.empty() ? std::string() : " (" + error + ")"));
    check(about(boneY(landed, "hip"), 0.43) && about(boneY(landed, "chest"), 0.73),
          "… and its skeleton goes with it, by the same amount");

    // A character whose body sets her height: the scale is hers, mesh and skeleton alike.
    pose::FigureData herFigure = load(library, presets / "Some Character.duf");
    const double scale = static_cast<double>(herFigure.figureScale);
    figureExtent(herFigure, cmLow, cmHigh);
    const pose::ModelData scaled = pose::toModelData(std::move(herFigure));
    modelExtent(scaled, low, high);
    check(about(scale, 0.9) && cmLow > 0.2f && about(high - low, (cmHigh - cmLow) * 0.009) && about(low, 0.0) &&
              about(boneY(scaled, "chest"), (83.0 - cmLow) * 0.009),
          "a character's own height scales her mesh and her skeleton together (nine tenths of a hundredth), "
          "and she is put on the floor too");
}

// --- 39. A wearable's shape follows hers smoothly ---
/// THE SMOOTH FOLLOW (followWearableShape): a wearable standing off a shaped figure's skin — hair —
/// follows her shape by a smooth field, so that a strand's points move alike. On a flat patch of
/// cage, a vertex every 2 cm, whose morph moves it out by half of how far along x it lies (a shape
/// that grows steadily across it): a strand 5 cm over the patch, a point every 2 mm.
void checkWearableFollow() {
    checktool::section("a wearable follows a shaped figure smoothly (the strands of hair standing off her skin)");
    std::vector<glm::vec3> cage, deltas;
    for (int ix = -10; ix <= 10; ++ix) {
        for (int iz = -10; iz <= 10; ++iz) {
            cage.push_back(glm::vec3(2.0f * static_cast<float>(ix), 0.0f, 2.0f * static_cast<float>(iz)));
            deltas.push_back(glm::vec3(0.0f, 0.5f * cage.back().x, 0.0f));
        }
    }
    const std::vector<uint8_t> eligible(cage.size(), 1);
    pose::FigureData           hair;
    hair.meshes.resize(2);
    std::vector<pose::Vertex>& strand = hair.meshes[0].vertices;
    for (int i = 0; i <= 50; ++i) {
        pose::Vertex v{};
        v.pos = glm::vec3(-5.0f + 0.2f * static_cast<float>(i), 5.0f, 0.3f);
        strand.push_back(v);
    }
    pose::Vertex onSkin{}, farOff{};
    onSkin.pos = glm::vec3(4.0f, 0.0f, 2.0f); // (on a cage vertex)
    farOff.pos = glm::vec3(4.0f, 30.0f, 2.0f); // (30 cm from her)
    strand.push_back(onSkin);
    strand.push_back(farOff);
    // ... and a strand that stands straight up from her, from 10 cm off to 22.
    std::vector<pose::Vertex>& rising = hair.meshes[1].vertices;
    for (int i = 0; i <= 60; ++i) {
        pose::Vertex v{};
        v.pos = glm::vec3(4.0f, 10.0f + 0.2f * static_cast<float>(i), 0.3f);
        rising.push_back(v);
    }
    pose::followWearableShape(hair, cage, deltas, eligible);
    float risingStep = 0.0f;
    for (int i = 0; i < 60; ++i) {
        const float a = rising[static_cast<std::size_t>(i)].pos.y - (10.0f + 0.2f * static_cast<float>(i));
        const float b = rising[static_cast<std::size_t>(i) + 1].pos.y - (10.0f + 0.2f * static_cast<float>(i + 1));
        risingStep = std::max(risingStep, std::abs(b - a));
    }
    // A strand's points move alike: no step between two neighbours (the nearest cage vertex alone
    // gives every 2 cm of strand one shift and steps a centimetre between them), and the strand
    // keeps the shape's own slope.
    float step = 0.0f, offSlope = 0.0f;
    for (int i = 0; i < 50; ++i) {
        const float a = strand[static_cast<std::size_t>(i)].pos.y, b = strand[static_cast<std::size_t>(i) + 1].pos.y;
        step = std::max(step, std::abs(b - a));
    }
    for (int i = 0; i <= 50; ++i) {
        const pose::Vertex& v = strand[static_cast<std::size_t>(i)];
        offSlope = std::max(offSlope, std::abs((v.pos.y - 5.0f) - 0.5f * v.pos.x));
    }
    char detail[280];
    std::snprintf(detail, sizeof detail, "the largest step between two points 2 mm apart %.2f mm; the furthest from the shape's own slope %.2f mm; "
                  "on the skin moved %.2f mm of 20; 30 cm off moved %.2f mm of 20; standing up from her, the largest step %.2f mm",
                  static_cast<double>(step * 10.0f), static_cast<double>(offSlope * 10.0f),
                  static_cast<double>((strand[51].pos.y - 0.0f) * 10.0f), static_cast<double>((strand[52].pos.y - 30.0f) * 10.0f),
                  static_cast<double>(risingStep * 10.0f));
    check(step <= 0.15f, "a strand 5 cm off the skin: no two neighbouring points are moved more than 1.5 mm apart", detail);
    check(offSlope <= 0.1f, "... and the strand takes the shape's own slope, within a millimetre", detail);
    check(std::abs(strand[51].pos.y - 2.0f) <= 0.01f, "a point on the skin goes with the skin under it", detail);
    check(std::abs(strand[52].pos.y - 32.0f) <= 0.5f, "a point 30 cm from her still goes with her", detail);
    check(risingStep <= 0.15f, "... and there is no distance from her at which a strand stops following (a strand from 10 to 22 cm off, no step)",
          detail);
}

// --- 37b. The clearance a wearable keeps: no vertex nearer her skin than it was modelled ---
void checkWearableClearance() {
    checktool::section("a wearable keeps its modelled clearance over a shaped figure (a scalp cap a fifth of a millimetre over the skull)");
    // Her skin: a 20 x 20 cm patch of cage, flat as the base figure's (y = 0) and, morphed, a hill
    // a centimetre high in its middle, falling to nothing 6 cm out — the cage is the surface here
    // (a level of subdivision changes nothing of the question). Wound so its normal is +y.
    pose::FitSurface       surface;
    std::vector<glm::vec3> cage, deltas;
    const int              n = 21;
    const auto             hillAt = [](float x, float z) {
        const float r2 = (x * x + z * z) / 36.0f;
        return r2 < 1.0f ? (1.0f - r2) * (1.0f - r2) : 0.0f;
    };
    for (int ix = 0; ix < n; ++ix) {
        for (int iz = 0; iz < n; ++iz) {
            const float x = -10.0f + static_cast<float>(ix), z = -10.0f + static_cast<float>(iz);
            cage.push_back(glm::vec3(x, 0.0f, z));
            deltas.push_back(glm::vec3(0.0f, hillAt(x, z), 0.0f));
            surface.base.push_back(cage.back());
            surface.morphed.push_back(cage.back() + deltas.back());
        }
    }
    for (int ix = 0; ix + 1 < n; ++ix) {
        for (int iz = 0; iz + 1 < n; ++iz) {
            const uint32_t a = static_cast<uint32_t>(ix * n + iz), b = static_cast<uint32_t>((ix + 1) * n + iz);
            const uint32_t c = static_cast<uint32_t>((ix + 1) * n + iz + 1), d = static_cast<uint32_t>(ix * n + iz + 1);
            surface.triangles.insert(surface.triangles.end(), {a, c, b, a, d, c});
        }
    }
    const std::vector<uint8_t> eligible(cage.size(), 1);
    // The hill's height under a point, as the TRIANGLES have it (the keep measures against them).
    const auto surfaceAt = [&](float x, float z) {
        const float fx = x + 10.0f, fz = z + 10.0f;
        const int   ix = std::min(std::max(static_cast<int>(std::floor(fx)), 0), n - 2);
        const int   iz = std::min(std::max(static_cast<int>(std::floor(fz)), 0), n - 2);
        const float u = fx - static_cast<float>(ix), w = fz - static_cast<float>(iz);
        const float ha = hillAt(-10.0f + static_cast<float>(ix), -10.0f + static_cast<float>(iz));
        const float hb = hillAt(-10.0f + static_cast<float>(ix + 1), -10.0f + static_cast<float>(iz));
        const float hc = hillAt(-10.0f + static_cast<float>(ix + 1), -10.0f + static_cast<float>(iz + 1));
        const float hd = hillAt(-10.0f + static_cast<float>(ix), -10.0f + static_cast<float>(iz + 1));
        return u >= w ? ha + u * (hb - ha) + w * (hc - hb) : ha + w * (hd - ha) + u * (hc - hd); // (a, c, b) / (a, d, c)
    };
    // A scalp cap modelled 0.2 mm over the flat skull, and four more vertices: one modelled 5 mm
    // INSIDE the skull, one 2 cm over it, one 3 cm over it, and one 10 cm up.
    pose::FigureData hair;
    hair.meshes.resize(1);
    std::vector<pose::Vertex>& cap = hair.meshes[0].vertices;
    for (int ix = -8; ix <= 8; ++ix) {
        for (int iz = -8; iz <= 8; ++iz) {
            pose::Vertex v{};
            v.pos = glm::vec3(0.5f * static_cast<float>(ix), 0.02f, 0.5f * static_cast<float>(iz));
            cap.push_back(v);
        }
    }
    const std::size_t capCount = cap.size();
    for (const float y : {-0.5f, 2.0f, 3.0f, 10.0f}) {
        pose::Vertex v{};
        v.pos = glm::vec3(0.25f, y, 0.25f);
        cap.push_back(v);
    }
    const auto over = [&](const pose::Vertex& v) { return v.pos.y - surfaceAt(v.pos.x, v.pos.z); };
    // The follow alone (as the fit was), then the follow with the clearance kept, each on a copy.
    pose::FigureData followed = hair, kept = hair;
    pose::followWearableShape(followed, cage, deltas, eligible, nullptr);
    pose::followWearableShape(kept, cage, deltas, eligible, &surface);
    const std::vector<pose::Vertex>& f = followed.meshes[0].vertices;
    const std::vector<pose::Vertex>& k = kept.meshes[0].vertices;
    float deepestFollowed = 0.0f, least = std::numeric_limits<float>::max(), most = 0.0f, moved = 0.0f;
    std::size_t pushed = 0, lowered = 0;
    for (std::size_t i = 0; i < capCount; ++i) {
        deepestFollowed = std::max(deepestFollowed, -over(f[i]));
        const float h = over(k[i]);
        least = std::min(least, h);
        if (k[i].pos.y > f[i].pos.y + 1e-6f) {
            ++pushed;
            moved = std::max(moved, k[i].pos.y - f[i].pos.y);
            most = std::max(most, h); // (a PUSHED vertex lands at its modelled clearance exactly)
        } else if (k[i].pos.y < f[i].pos.y - 1e-6f) {
            ++lowered;
        }
    }
    char detail[360];
    std::snprintf(detail, sizeof detail,
                  "the follow alone leaves the cap %.3f mm under the hill at the deepest; with the clearance kept the cap stands %.3f mm "
                  "over the skin at the least, a pushed vertex %.3f mm at the most (%zu of %zu vertices pushed, by %.3f mm at most, %zu pulled in); the vertex modelled 5 mm inside ends %.2f mm "
                  "inside (%.2f by the follow), 2 cm over ends %.2f over (%.2f), 3 cm %.2f (%.2f), 10 cm %.3f (%.3f)",
                  static_cast<double>(deepestFollowed * 10.0f), static_cast<double>(least * 10.0f), static_cast<double>(most * 10.0f), pushed, capCount,
                  static_cast<double>(moved * 10.0f), lowered, static_cast<double>(-over(k[capCount]) * 10.0f), static_cast<double>(-over(f[capCount]) * 10.0f),
                  static_cast<double>(over(k[capCount + 1]) * 10.0f), static_cast<double>(over(f[capCount + 1]) * 10.0f),
                  static_cast<double>(over(k[capCount + 2]) * 10.0f), static_cast<double>(over(f[capCount + 2]) * 10.0f),
                  static_cast<double>(over(k[capCount + 3]) * 10.0f), static_cast<double>(over(f[capCount + 3]) * 10.0f));
    check(deepestFollowed > 0.005f, "the follow alone leaves part of the cap UNDER the shaped skull (the fault the keep is for)", detail);
    check(least >= 0.02f - 0.001f, "with the clearance kept no vertex of the cap is nearer the skin than its modelled 0.2 mm", detail);
    check(most <= 0.022f, "... and a pushed vertex lands AT its modelled clearance (within a slope's own hundredths), never past it", detail);
    check(pushed > 0 && pushed < capCount && lowered == 0, "... the vertices the follow left short were pushed, the rest left where the follow put them, none pulled in", detail);
    check(std::abs(-over(k[capCount]) - 0.5f) <= 0.003f, "a vertex modelled 5 mm inside the skull is kept 5 mm inside, no further", detail);
    check(over(k[capCount + 1]) >= 2.0f - 0.003f && over(k[capCount + 1]) <= over(f[capCount + 1]) + 0.2f, "a vertex modelled 2 cm over it stands 2 cm over it", detail);
    check(over(k[capCount + 2]) >= 3.0f - 0.003f, "a vertex modelled 3 cm over it stands 3 cm over it", detail);
    check(std::abs(k[capCount + 3].pos.y - f[capCount + 3].pos.y) <= 1e-6f, "a vertex modelled out of the keep's reach (10 cm up) keeps the follow's place", detail);
}

// --- 37c. THE COVER: a cap lying on her skin hides it, at rest and posed (wearablecover.h) ---
void checkWearableCover() {
    checktool::section("THE COVER: a hair's cap hides her skin — a margin over it, and her skinning under it; a hair base, the margin alone");
    // Her skin: a dome, a sphere of 12 cm, meshed finely (a quarter of a centimetre), as her
    // subdivided skin is; her weights run from joint 0 on her left to joint 1 on her right, and one
    // corrective of hers moves her skin up by a millimetre on her right (x > 2 cm).
    constexpr float R = 12.0f;
    const auto      sphere = [&](float x, float z) { return glm::vec3(x, std::sqrt(R * R - x * x - z * z), z); };
    pose::FigureFitBasis basis;
    pose::FitSurface&    s = basis.surface;
    const int            n = 73; // -9 .. 9 cm, a quarter of a centimetre apart
    for (int ix = 0; ix < n; ++ix) {
        for (int iz = 0; iz < n; ++iz) {
            const float     x = -9.0f + 0.25f * static_cast<float>(ix), z = -9.0f + 0.25f * static_cast<float>(iz);
            const glm::vec3 p = sphere(x, z);
            s.morphed.push_back(p);
            s.base.push_back(p);
            s.normals.push_back(glm::normalize(p));
            const float w0 = (x + 9.0f) / 18.0f;
            s.joints.push_back(glm::uvec4(0, 1, 0, 0));
            s.weights.push_back(glm::vec4(w0, 1.0f - w0, 0.0f, 0.0f));
        }
    }
    for (int ix = 0; ix + 1 < n; ++ix) {
        for (int iz = 0; iz + 1 < n; ++iz) {
            const uint32_t a = static_cast<uint32_t>(ix * n + iz), b = static_cast<uint32_t>((ix + 1) * n + iz);
            const uint32_t c = static_cast<uint32_t>((ix + 1) * n + iz + 1), d = static_cast<uint32_t>(ix * n + iz + 1);
            s.triangles.insert(s.triangles.end(), {a, b, c, a, c, d});
        }
    }
    pose::PoseCorrective fold;
    fold.id = "her-fold";
    for (uint32_t i = 0; i < s.morphed.size(); ++i) {
        if (s.morphed[i].x > 2.0f) {
            fold.deltas.emplace_back(i, glm::vec3(0.0f, 0.1f, 0.0f));
        }
    }
    basis.correctives.push_back(fold);
    // The cap: coarse (two centimetres a face), its vertices 0.2 mm over the dome — between them its
    // flat faces cut under the curved skin, which shows through (the fault). Skinned by its file to
    // joint 2. A strand lying 2 mm over the cap's middle, and one 3 cm up.
    pose::FigureData hair;
    hair.meshes.resize(2);
    pose::FigureMesh& cap = hair.meshes[0];
    cap.materialZone = "Cap";
    const int m = 9; // -8 .. 8 cm
    for (int ix = 0; ix < m; ++ix) {
        for (int iz = 0; iz < m; ++iz) {
            pose::Vertex v{};
            const glm::vec3 p = sphere(-8.0f + 2.0f * static_cast<float>(ix), -8.0f + 2.0f * static_cast<float>(iz));
            v.pos = p + 0.02f * glm::normalize(p);
            v.normal = glm::normalize(p);
            v.joints = glm::uvec4(2, 0, 0, 0);
            v.weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
            cap.baseVertex.push_back(static_cast<uint32_t>(cap.vertices.size()));
            cap.vertices.push_back(v);
        }
    }
    for (int ix = 0; ix + 1 < m; ++ix) {
        for (int iz = 0; iz + 1 < m; ++iz) {
            const uint32_t a = static_cast<uint32_t>(ix * m + iz), b = static_cast<uint32_t>((ix + 1) * m + iz);
            const uint32_t c = static_cast<uint32_t>((ix + 1) * m + iz + 1), d = static_cast<uint32_t>(ix * m + iz + 1);
            cap.indices.insert(cap.indices.end(), {a, b, c, a, c, d});
        }
    }
    pose::FigureMesh& strand = hair.meshes[1];
    strand.materialZone = "Strand";
    for (const float lift : {0.2f, 3.0f}) {
        for (int k = 0; k < 3; ++k) {
            pose::Vertex v{};
            const glm::vec3 p = sphere(-1.0f + static_cast<float>(k), 0.5f);
            v.pos = p + (0.02f + lift) * glm::normalize(p);
            v.joints = glm::uvec4(2, 0, 0, 0);
            v.weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
            strand.baseVertex.push_back(static_cast<uint32_t>(cap.vertices.size() + strand.vertices.size()));
            strand.vertices.push_back(v);
        }
    }
    strand.indices = {0, 1, 2, 3, 4, 5};
    hair.baseVertexCount = static_cast<uint32_t>(cap.vertices.size() + strand.vertices.size());
    // Read as the fit reads it, before and after.
    const auto read = [&](const pose::FigureData& h) {
        std::vector<glm::vec3> capPos;
        for (const pose::Vertex& v : h.meshes[0].vertices) {
            capPos.push_back(v.pos);
        }
        return pose::readCover(s.morphed, s.normals, capPos, h.meshes[0].indices, 1.0f);
    };
    const pose::CoverReading before = read(hair);
    pose::FigureData covered = hair;
    const pose::CoverReport report = pose::coverHerSkin(covered, basis);
    const pose::CoverReading after = read(covered);
    // How the strand stands over the cap (its middle vertex against the cap's surface along the
    // normal), before and after; and the far strand's move.
    const auto strandOver = [&](const pose::FigureData& h) {
        const glm::vec3 p = h.meshes[1].vertices[1].pos;
        const glm::vec3 nrm = glm::normalize(p);
        float           capHere = 0.0f;
        float           best = 1e9f;
        for (const pose::Vertex& v : h.meshes[0].vertices) { // (the cap vertex nearest: its height)
            const float d = glm::length(glm::normalize(v.pos) - nrm);
            if (d < best) {
                best = d;
                capHere = glm::length(v.pos);
            }
        }
        return glm::length(p) - capHere;
    };
    const float farMoved = glm::length(covered.meshes[1].vertices[4].pos - hair.meshes[1].vertices[4].pos);
    // Her weights, at the cap's vertices, against hers at the spot: joint 0's share (x + 9) / 18.
    float       weightOff = 0.0f;
    std::size_t herJoints = 0;
    for (const pose::Vertex& v : covered.meshes[0].vertices) {
        float w0 = 0.0f, w1 = 0.0f;
        for (int k = 0; k < 4; ++k) {
            w0 += v.joints[k] == 0u ? v.weights[k] : 0.0f;
            w1 += v.joints[k] == 1u ? v.weights[k] : 0.0f;
        }
        herJoints += std::abs(w0 + w1 - 1.0f) < 1e-4f ? 1 : 0;
        const float spotX = v.pos.x * R / glm::length(v.pos); // (the dome's spot under it, along its normal)
        weightOff = std::max(weightOff, std::abs(w0 - (spotX + 9.0f) / 18.0f));
    }
    // Her corrective, carried: a cap vertex on her right moves as her skin there does, one on her
    // left not at all.
    float rightDelta = 0.0f, leftDelta = 0.0f;
    bool  carried = covered.correctives.size() == 1 && covered.correctives[0].id == "her-fold";
    for (const pose::PoseCorrective& c : covered.correctives) {
        for (const auto& [index, delta] : c.deltas) {
            const glm::vec3 p = covered.meshes[0].vertices[index].pos;
            if (p.x > 4.0f) {
                rightDelta = std::max(rightDelta, delta.y);
            }
            if (p.x < -1.0f) {
                leftDelta = std::max(leftDelta, std::abs(delta.y));
            }
        }
    }
    char detail[420];
    std::snprintf(detail, sizeof detail,
                  "as fitted %zu of her %zu vertices under the cap stand through it (%.3f mm at most); covered %zu through, the least gap "
                  "%.3f mm, %d zone(s), %d round(s), the cap lifted %.3f mm at most; the strand stood %.3f mm over the cap and stands %.3f; "
                  "the far strand moved %.4f mm; %zu of %zu cap vertices on her joints, her weights within %.4f; correctives carried %zu, "
                  "a right vertex moved %.3f mm by it, a left one %.4f",
                  before.through, before.under, static_cast<double>(before.deepest * 10.0f), after.through,
                  static_cast<double>(after.nearest * 10.0f), report.zones, report.rounds, static_cast<double>(report.mostLift * 10.0f),
                  static_cast<double>(strandOver(hair) * 10.0f), static_cast<double>(strandOver(covered) * 10.0f),
                  static_cast<double>(farMoved * 10.0f), herJoints, covered.meshes[0].vertices.size(), static_cast<double>(weightOff),
                  covered.correctives.size(), static_cast<double>(rightDelta * 10.0f), static_cast<double>(leftDelta * 10.0f));
    check(before.through > 0, "as fitted, her finer, curved skin stands through the cap's flat faces (the fault)", detail);
    check(report.zones == 1 && covered.meshes[0].coversSkin && !covered.meshes[1].coversSkin,
          "the cap is found to cover her skin; the strand is not", detail);
    check(after.through == 0 && after.nearest >= 0.05f - 0.002f, "covered, none of her skin stands through the cap, and none within half a millimetre of it", detail);
    check(strandOver(covered) >= strandOver(hair) - 0.005f, "the strand lying on the cap rides up with it: it is no nearer the cap than it was", detail);
    check(farMoved <= 1e-6f, "a strand 3 cm up is left where it was", detail);
    check(herJoints == covered.meshes[0].vertices.size() && weightOff <= 0.002f,
          "every cap vertex takes her skin weights at the spot under it", detail);
    check(carried && rightDelta >= 0.1f - 0.002f && leftDelta <= 1e-6f,
          "her corrective that moves the skin under the cap moves the cap as much, and nowhere else", detail);
    // A HAIR BASE: a mesh standing 6 mm off the dome, which dips a tenth of a millimetre under the
    // skin at its middle (a base touching the skull at the crown): no cap (a fifth of it is within
    // 3 mm), but all of it lies within a centimetre — the margin for it, and its own weighting kept.
    pose::FigureData based;
    based.meshes.resize(1);
    pose::FigureMesh& base = based.meshes[0];
    base.materialZone = "Base";
    const int b = 9; // -4 .. 4 cm
    for (int ix = 0; ix < b; ++ix) {
        for (int iz = 0; iz < b; ++iz) {
            pose::Vertex    v{};
            const bool      middle = ix == b / 2 && iz == b / 2;
            const glm::vec3 p = sphere(-4.0f + static_cast<float>(ix), -4.0f + static_cast<float>(iz));
            v.pos = p + (middle ? -0.01f : 0.6f) * glm::normalize(p);
            v.normal = glm::normalize(p);
            v.joints = glm::uvec4(2, 0, 0, 0);
            v.weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
            base.baseVertex.push_back(static_cast<uint32_t>(base.vertices.size()));
            base.vertices.push_back(v);
        }
    }
    for (int ix = 0; ix + 1 < b; ++ix) {
        for (int iz = 0; iz + 1 < b; ++iz) {
            const uint32_t a = static_cast<uint32_t>(ix * b + iz), c1 = static_cast<uint32_t>((ix + 1) * b + iz);
            const uint32_t c2 = static_cast<uint32_t>((ix + 1) * b + iz + 1), d = static_cast<uint32_t>(ix * b + iz + 1);
            base.indices.insert(base.indices.end(), {a, c1, c2, a, c2, d});
        }
    }
    based.baseVertexCount = static_cast<uint32_t>(base.vertices.size());
    const pose::CoverReading baseBefore = read(based);
    const pose::CoverReport  baseReport = pose::coverHerSkin(based, basis);
    const pose::CoverReading baseAfter = read(based);
    bool ownWeights = true;
    for (const pose::Vertex& v : based.meshes[0].vertices) {
        ownWeights = ownWeights && v.joints[0] == 2u && v.weights[0] == 1.0f;
    }
    char baseDetail[260];
    std::snprintf(baseDetail, sizeof baseDetail,
                  "as fitted %zu of her vertices through the base (%.3f mm at most); after %zu, the least gap %.3f mm; %d zone(s), %d of them a base; "
                  "its own weights kept %d, correctives carried %zu",
                  baseBefore.through, static_cast<double>(baseBefore.deepest * 10.0f), baseAfter.through,
                  static_cast<double>(baseAfter.nearest * 10.0f), baseReport.zones, baseReport.bases, ownWeights ? 1 : 0,
                  based.correctives.size());
    check(baseBefore.through > 0 && baseReport.zones == 1 && baseReport.bases == 1 && based.meshes[0].coversSkin,
          "a hair base standing off the skull but touching it is found as a base (as fitted her skin stands through it there)", baseDetail);
    check(baseAfter.through == 0 && baseAfter.nearest >= 0.05f - 0.002f, "... it is given the margin: none of her skin through it, none within half a millimetre", baseDetail);
    check(ownWeights && based.correctives.empty(), "... and keeps its own skinning (a base's weights are its strands')", baseDetail);
}

// --- 38. Wearables: loaded against the figure they are fitted onto, subdivided as their files say ---
// --- The parts a preset hides ------------------------------------------------------------------
// A figure's polygons are sorted into face groups named after its bones, and a preset shows or
// hides a part by that bone's Visible channel: set on the scene's node, or driven by a dial (a
// hairstyle's "hide the back hair"). hidePartsOf (figureimporter.cpp) leaves a hidden part out.
void checkHiddenParts(const fs::path& library, const fs::path& presets) {
    checktool::section("the parts a preset hides are left out (a hairstyle's unused styles)");
    // The box, its four sides the hip's part and its bottom and top the chest's.
    json parted = baseFigure();
    json& geometry = parted["geometry_library"][0];
    geometry["polygon_groups"] = {{"count", 2}, {"values", {"hip", "chest"}}};
    int face = 0;
    for (auto& polygon : geometry["polylist"]["values"]) {
        polygon[0] = (face == 0 || face == 5) ? 1 : 0; // (the bottom, the four sides, the top)
        ++face;
    }
    const std::string file = "/data/Maker/Parted/Parted.dsf";
    parted["asset_info"]["id"] = file;
    writeJson(library / "data/Maker/Parted/Parted.dsf", parted);
    // A switch that hides the chest: its formula takes the chest's Visible to nothing.
    const std::string hideFile = "/data/Maker/Parted/Morphs/Maker/Base/Hide%20Chest.dsf";
    writeJson(library / "data/Maker/Parted/Morphs/Maker/Base/Hide Chest.dsf",
              {{"file_version", "0.6.0.0"},
               {"asset_info", {{"id", hideFile}, {"type", "modifier"}}},
               {"modifier_library",
                json::array({{{"id", "Hide Chest"},
                              {"parent", file + "#Figure"},
                              {"channel", {{"id", "value"}, {"type", "bool"}, {"value", false}}},
                              {"formulas",
                               json::array({{{"output", "chest:" + file + "#chest?extra/studio_node_channels/channels/Visible"},
                                             {"operations",
                                              json::array({push("Figure:#Hide%20Chest?value"), push(-1.0), json{{"op", "mult"}}})}}})}}})}});
    const auto sceneNode = [&](const std::string& id, const std::string& parent, const json& visible = json()) {
        json node = {{"id", id}, {"url", file + "#" + id}};
        if (id == "Figure") {
            node["geometries"] = json::array({{{"id", "geometry-1"}, {"url", file + "#geometry"}}});
        } else {
            node["parent"] = "#" + parent;
        }
        if (!visible.is_null()) {
            node["extra"] = json::array(
                {{{"type", "studio_node_channels"},
                  {"channels", json::array({{{"channel", {{"id", "Visible"}, {"type", "bool"}, {"current_value", visible}}}}})}}});
        }
        return node;
    };
    const auto hideDial = [&](bool on) {
        return json{{"id", "Hide Chest"},
                    {"url", hideFile + "#Hide%20Chest"},
                    {"parent", "#Figure"},
                    {"channel", {{"id", "value"}, {"type", "bool"}, {"current_value", on}}}};
    };
    const auto trianglesOf = [](const pose::FigureData& fig) {
        std::size_t n = 0;
        for (const pose::FigureMesh& m : fig.meshes) {
            n += m.indices.size() / 3;
        }
        return n;
    };
    const auto hiddenIs = [](const pose::FigureData& fig, const std::string& id, std::size_t polygons) {
        return fig.shape.hidden.size() == 1 && fig.shape.hidden[0].id == id && fig.shape.hidden[0].polygons == polygons;
    };

    writeJson(presets / "Parted Whole.duf",
              preset(json::array({sceneNode("Figure", ""), sceneNode("hip", "Figure"), sceneNode("chest", "hip", true)}),
                     json::array({hideDial(false)})));
    const pose::FigureData whole = load(library, presets / "Parted Whole.duf");
    const std::size_t      all = trianglesOf(whole);
    check(all > 0 && whole.shape.hidden.empty(), "a figure whose switch is off keeps every part");

    writeJson(presets / "Parted Hidden.duf",
              preset(json::array({sceneNode("Figure", ""), sceneNode("hip", "Figure"), sceneNode("chest", "hip", true)}),
                     json::array({hideDial(true)})));
    const pose::FigureData hidden = load(library, presets / "Parted Hidden.duf");
    check(hiddenIs(hidden, "chest", 2), "a switch that drives a bone's Visible to nothing hides that bone's part: two polygons, reported");
    check(trianglesOf(hidden) * 3 == all * 2, "… and its polygons are left out of the surface (" + std::to_string(trianglesOf(hidden)) +
                                                  " triangles of " + std::to_string(all) + ")");
    bool topZoneGone = true;
    for (const pose::FigureMesh& m : hidden.meshes) {
        topZoneGone = topZoneGone && (m.materialZone != "Eye Moisture" || m.indices.empty());
    }
    check(topZoneGone, "… a material zone that was all of the hidden part's has no surface left");
    check(hidden.bones.size() == whole.bones.size() && boneNamed(hidden, "chest") != nullptr,
          "… while the skeleton is as it was: the hidden part's bone is still a bone");

    writeJson(presets / "Parted Node.duf",
              preset(json::array({sceneNode("Figure", ""), sceneNode("hip", "Figure", false), sceneNode("chest", "hip")}),
                     json::array()));
    const pose::FigureData byNode = load(library, presets / "Parted Node.duf");
    check(hiddenIs(byNode, "hip", 4), "a node the scene itself says is not visible hides its part too");

    writeJson(presets / "Parted Figure.duf",
              preset(json::array({sceneNode("Figure", "", false), sceneNode("hip", "Figure"), sceneNode("chest", "hip")}),
                     json::array()));
    const pose::FigureData figureHidden = load(library, presets / "Parted Figure.duf");
    check(figureHidden.shape.hidden.empty() && trianglesOf(figureHidden) == all,
          "a figure saved hidden as a whole is imported whole (it was asked for)");
}

void checkWearables(const fs::path& library, const fs::path& presets) {
    // The library's follower — the Lashes, one quad — fitted onto the figure as a WEARABLE: a scene
    // node fitted to her (conform_target), its geometry instance saying what kind of surface it is.
    const auto piece = [](const std::string& id, const json& instanceKeys, bool fitted = true) {
        json instance = {{"id", id + " Shape"}, {"url", "/data/Maker/Lashes/Lashes.dsf#Lashes%20Shape"}};
        for (const auto& [key, value] : instanceKeys.items()) {
            instance[key] = value;
        }
        json node = {{"id", id},
                     {"url", "/data/Maker/Lashes/Lashes.dsf#Lashes%20Figure"},
                     {"geometries", json::array({instance})}};
        if (fitted) {
            node["conform_target"] = "#Figure";
        } else {
            node["parent"] = "#Figure"; // (a prop on a bone: attached, not fitted)
        }
        return node;
    };
    const auto writeWearable = [&](const std::string& name, json nodes, json modifiers = json::array()) {
        const fs::path file = presets / (name + ".duf");
        writeJson(file, {{"file_version", "0.6.0.0"},
                         {"asset_info", {{"type", "wearable"}}},
                         {"scene", {{"nodes", std::move(nodes)}, {"modifiers", std::move(modifiers)}}}});
        return file.string();
    };
    const auto boneY = [](const pose::ModelData& model, const std::string& name) {
        for (const pose::ModelBone& b : model.bones) {
            if (b.name == name) {
                return static_cast<double>(b.bindGlobal[3].y);
            }
        }
        return -1e9;
    };

    // THE FIGURE SHE IS: imported once, with what a wearable needs of her (FigureData::fitBasis) —
    // and authored 7 cm off the floor, so that putting her on it moves her (toModelData).
    json raised = baseFigure();
    for (auto& vertex : raised["geometry_library"][0]["vertices"]["values"]) {
        vertex[1] = vertex[1].get<double>() + 7.0;
    }
    writeJson(library / "data/Maker/Wearer/Wearer.dsf", raised);
    pose::FigureData wearer = load(library, library / "data/Maker/Wearer/Wearer.dsf");
    const std::shared_ptr<pose::FigureFitBasis> basis = wearer.fitBasis;
    const std::vector<pose::FigureBone> herBones = wearer.bones;
    check(basis != nullptr && !herBones.empty() && basis->bones.size() == herBones.size(),
          "a figure comes with what a wearable fitted onto her later needs of her: her skeleton, in her order "
          "(fitBasis)");
    if (basis == nullptr) {
        return;
    }
    const pose::ModelData her = pose::toModelData(std::move(wearer));
    check(std::abs(basis->floorShift - 0.07f) < 1e-4f,
          "… and putting her on the floor records how far she was moved down (" + std::to_string(basis->floorShift) +
              "), for a wearable to be moved alike");

    // A wearable LOADED AGAINST HER (FigureImporter::loadWearable): she is not imported again.
    const auto fit = [&](const std::string& file) {
        try {
            return pose::FigureImporter().loadWearable(file, {library.string()}, *basis);
        } catch (const std::exception& e) {
            check(false, std::string("a wearable loads against the figure (") + e.what() + ")");
            return pose::FigureData();
        }
    };
    // How many render vertices the wearable @p file brought.
    const auto verticesOf = [](const pose::FigureData& fig, const std::string& file) {
        std::size_t n = 0;
        for (const pose::FigureMesh& m : fig.meshes) {
            if (m.wearable == file) {
                n += m.vertices.size();
            }
        }
        return n;
    };
    const auto lowestOf = [](const pose::FigureData& fig) {
        float lowest = 1e9f;
        for (const pose::FigureMesh& m : fig.meshes) {
            for (const pose::Vertex& v : m.vertices) {
                lowest = std::min(lowest, v.pos.y);
            }
        }
        return lowest;
    };

    // Subdivided AS ITS FILE SAYS: the quad has 4 corners, once subdivided 9 points.
    const std::string polygon = writeWearable("Polygon Lashes", json::array({piece("Lashes Figure", {{"type", "polygon_mesh"}})}));
    const std::string surface = writeWearable(
        "Surface Lashes", json::array({piece("Lashes Figure", {{"type", "subdivision_surface"}, {"current_subdivision_level", 1}})}));
    const std::string baseLevel = writeWearable(
        "Base Level Lashes", json::array({piece("Lashes Figure", {{"type", "subdivision_surface"}, {"current_subdivision_level", 0}})}));
    const std::string silent = writeWearable("Silent Lashes", json::array({piece("Lashes Figure", json::object())}));
    pose::FigureData asPolygon = fit(polygon);
    const pose::FigureData asSurface = fit(surface);
    const pose::FigureData asBaseLevel = fit(baseLevel);
    const pose::FigureData asSilent = fit(silent);
    std::size_t total = 0;
    for (const pose::FigureMesh& m : asPolygon.meshes) {
        total += m.vertices.size();
    }
    check(verticesOf(asPolygon, polygon) == 4 && total == 4,
          "a wearable whose geometry is a POLYGON MESH is fitted as it was modelled: not subdivided (" +
              std::to_string(verticesOf(asPolygon, polygon)) + " vertices) — hair cards, mostly; and it is the "
              "wearable alone, none of her own zones (" + std::to_string(total) + ")");
    check(verticesOf(asSurface, surface) == 9, "… one declared a subdivision surface at level 1 is subdivided once (" +
                                                   std::to_string(verticesOf(asSurface, surface)) + ")");
    check(verticesOf(asBaseLevel, baseLevel) == 4, "… one at level 0 is not (" + std::to_string(verticesOf(asBaseLevel, baseLevel)) + ")");
    check(verticesOf(asSilent, silent) == 9, "… and one whose file says nothing is subdivided once, as every figure file was (" +
                                                 std::to_string(verticesOf(asSilent, silent)) + ")");

    // ITS SKELETON IS HERS, in her order, its own bones (if any) after hers: the joint indices its
    // skin weights name are her joints, so her pose drives it.
    bool hersFirst = asPolygon.bones.size() >= herBones.size();
    for (std::size_t i = 0; hersFirst && i < herBones.size(); ++i) {
        hersFirst = asPolygon.bones[i].name == herBones[i].name;
    }
    check(hersFirst, "a wearable's skeleton is the figure's, in her order (" + std::to_string(asPolygon.bones.size()) + " bones, " +
                         std::to_string(herBones.size()) + " hers): her pose drives it");

    // … AND IT COMES INTO THE SCENE AS SHE IS: in her units, moved down onto the floor by as much as
    // she was (toModelData's `fitTo`), so its bones stand where hers do.
    const float lashesCm = lowestOf(asPolygon);
    const pose::ModelData hair = pose::toModelData(std::move(asPolygon), nullptr, basis.get());
    float hairLowest = 1e9f;
    for (const pose::MeshData& m : hair.meshes) {
        for (const pose::Vertex& v : m.vertices) {
            hairLowest = std::min(hairLowest, v.pos.y);
        }
    }
    check(about(hairLowest, lashesCm * 0.01 - 0.07) && about(boneY(hair, "hip"), boneY(her, "hip")) &&
              about(boneY(hair, "chest"), boneY(her, "chest")),
          "a wearable's model is put where she is: moved down onto the floor with her (" + std::to_string(hairLowest) +
              " m), its bones where hers are");

    // A preset of SEVERAL fitted figures (a hairstyle made of parts) brings every one; a prop on a
    // bone beside them (attached, not fitted) is no part of it.
    const std::string parts = writeWearable("Two Parts", json::array({piece("Lashes Figure", {{"type", "polygon_mesh"}}),
                                                                      piece("Lashes Two", {{"type", "polygon_mesh"}}),
                                                                      piece("Shield", {{"type", "polygon_mesh"}}, false)}));
    const pose::FigureData withParts = fit(parts);
    check(verticesOf(withParts, parts) == 8,
          "a wearable preset of two fitted figures brings both (" + std::to_string(verticesOf(withParts, parts)) +
              " vertices), and a prop on a bone beside them is left out");

    // A file that is not there, and one that names no figure at all (a pose preset), are refused.
    bool refusedNowhere = false;
    try {
        pose::FigureImporter().loadWearable((presets / "Nowhere.duf").string(), {library.string()}, *basis);
    } catch (const std::exception&) {
        refusedNowhere = true;
    }
    check(refusedNowhere, "a wearable that is not there is refused");
    writeJson(presets / "No Figure.duf", preset(json::array(), json::array()));
    bool refusedFigure = false;
    try {
        pose::FigureImporter().loadWearable((presets / "No Figure.duf").string(), {library.string()}, *basis);
    } catch (const pose::FigureImportError& e) {
        refusedFigure = e.kind() == pose::FigureImportError::Kind::NotAFigure;
    } catch (const std::exception&) {
    }
    check(refusedFigure, "… and a file that names no figure at all is no wearable (NotAFigure)");

    // STRAND-BASED hair (its strands made from guide curves when the scene is rendered) is told
    // from cards by its scene's modifier; hair made ready for a simulation is not strand-based.
    const json strandsModifier = {{"id", "Strands"},
                                  {"extra", json::array({{{"type", "studio/modifier/dynamic_generate_hair"}}})}};
    const json simulationModifier = {{"id", "Simulation"},
                                     {"extra", json::array({{{"type", "studio/modifier/dynamic_simulation"}}})}};
    const std::string strands =
        writeWearable("Strand Hair", json::array({piece("Lashes Figure", {{"type", "polygon_mesh"}})}), json::array({strandsModifier}));
    const std::string simulated = writeWearable(
        "Simulated Hair", json::array({piece("Lashes Figure", {{"type", "polygon_mesh"}})}), json::array({simulationModifier}));
    const auto kindOf = [](const std::string& file, bool& generated, std::string& name) {
        std::ifstream in(file, std::ios::binary);
        std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        generated = false;
        return pose::figureFileKind(std::move(bytes), &name, &generated);
    };
    bool generated = false, simulatedGenerated = true;
    std::string name, simulatedName;
    const pose::FigureFileKind strandKind = kindOf(strands, generated, name);
    const pose::FigureFileKind simulatedKind = kindOf(simulated, simulatedGenerated, simulatedName);
    check(strandKind == pose::FigureFileKind::Wearable && generated,
          "hair whose strands are generated from guide curves is a wearable that says so (generatedStrands)");
    check(simulatedKind == pose::FigureFileKind::Wearable && !simulatedGenerated,
          "… and hair made ready for a simulation is not strand-based");
}

int runChecks() {
    // The synthetic library's folder: one of THIS process's own under the OS temp folder, removed
    // when the run ends — however it ends. (It was one fixed folder: two runs at once — two build
    // configurations under CTest — deleted each other's files in mid-run.)
    const checktool::TempDir run("figure-check");
    if (!run.valid()) {
        return checktool::exitCode();
    }
    const fs::path& library = run.path();
    writeLibrary(library);
    const fs::path presets = library / "People/Figure/Characters";
    writeSharedPresets(presets);

    checkOneDialDrivesSeveralShapes(library, presets);
    checkHiddenParts(library, presets);
    checkDialedAndDrivenIsLimited(library, presets);
    checkSplines(library, presets);
    checkSceneOfSeveralFigures(library, presets);
    checkControlInThePreset(library, presets);
    checkWhatCannotBeAppliedIsSaid(library, presets);
    checkEmbeddedProp(library, presets);
    checkWearableAfterPlaceholder(library, presets);
    checkBrokenMorphFile(library, presets);
    checkSkeletonParentsFirst(library, presets);
    checkGateReadsThePreset(library, presets);
    checkDrivenMorphNowhere(library, presets);
    checkEntryWithoutValueIsNoDial(library, presets);
    checkCrossFileMaterialBase(library, presets);
    checkUntaggedGeometryKeepsUvs(library, presets);
    checkForeignCorrectiveRefused(library, presets);
    checkGateDividedByDial(library, presets);
    checkWalkVocabulary(library, presets);
    checkUnreadableCorrectiveRefused(library, presets);
    checkLinearDriverStaysLinear(library, presets);
    checkDriverJointWithSpace(library, presets);
    checkFailureKinds(library, presets);
    checkReferencesStayUnderTheRoots(library, presets);
    checkSkinVertexCount(library, presets);
    checkEmptyProgramIsNoGate(library, presets);
    checkSiblingBaseCorrectives(library, presets);
    checkColonInAnId();
    checkDamagedParts(library, presets);
    checkCompressedFiles(library, presets);
    checkForeignMorphDrivesNothing(library, presets);
    checkLoopsAndHeights(library, presets);
    checkMalformedPrograms(library, presets);
    checkGatesNamedByIdAlone(library, presets);
    checkMapsThroughTheImageLibrary(library, presets);
    checkWalkRules(library, presets);
    checkSkinForms(library, presets);
    checkSkinLobes(library, presets);
    checkModelStep(library, presets);
    checkWearables(library, presets);
    checkWearableFollow();
    checkWearableClearance();
    checkWearableCover();

    return checktool::finish();
}

/// What the tool says of itself: for --help, and for an argument it does not know.
const char* const kUsage =
    "usage: PoseStudioFigureCheck                                   the checks of the native figure importer\n"
    "                                                               (CTest figure-shape-check)\n"
    "       PoseStudioFigureCheck --report <preset> [content root ...]  what a real preset imports as\n"
    "       PoseStudioFigureCheck --dump <preset> [content root ...]    the same import, whole: two builds are\n"
    "                                                               compared by it\n"
    "       PoseStudioFigureCheck --wearable <figure> <wearable> [content root ...]  the wearable fitted onto\n"
    "                                                               her: where its surface and her skin cross\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {{"--report", 1}, {"--dump", 1}, {"--wearable", 2}}, kUsage); code >= 0) {
        return code;
    }
    if (argc >= 3 && (std::string(argv[1]) == "--report" || std::string(argv[1]) == "--dump")) {
        std::vector<std::string> roots;
        for (int i = 3; i < argc; ++i) {
            roots.emplace_back(argv[i]);
        }
        return std::string(argv[1]) == "--dump" ? figurecheck::dump(argv[2], std::move(roots))
                                                : figurecheck::report(argv[2], std::move(roots));
    }
    if (argc >= 4 && std::string(argv[1]) == "--wearable") {
        std::vector<std::string> roots;
        for (int i = 4; i < argc; ++i) {
            roots.emplace_back(argv[i]);
        }
        return figurecheck::wearable(argv[2], argv[3], std::move(roots));
    }
    return runChecks();
}
