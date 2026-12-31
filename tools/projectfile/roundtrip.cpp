// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file roundtrip.cpp
 * @brief Round-trip and rejection checks for the two scene files the application writes: the
 *        `.pss` project (scene/projectfile.h) and the `.pose` file (scene/posefile.h).
 *
 * A standalone guard for the file-format contracts. THE PROJECT: it writes a fully-populated
 * ProjectDocument — two figures with a pose, pins, a transform and a zone's material with its
 * overlays; an environment with every lighting dial off its default; four light objects; the
 * cartoon renderer's settings; a camera — reads it back and compares it value for value, then
 * feeds the reader the failure cases (bad JSON, wrong marker, higher version, missing file,
 * malformed and out-of-range values) and forward-compatibility documents with unknown fields;
 * and THE VIEW — the shade mode a scene was saved in, stored by its picker row's name.
 * THE POSE FILE: a round trip that must come back bit for bit, and the reader's line rules.
 * BOTH WRITERS: a save replaces the file in one step or leaves it as it was, a path is UTF-8
 * whatever the system's code page, and a value that is no finite number is not written.
 *
 * It compiles only the codecs — `scene/projectfile.cpp` and `scene/posefile.cpp` with what the
 * project's document is made of: the material's own codec and name tables (`materialjson.cpp`,
 * `materialparams.cpp`) and the cartoon settings (`toonsettings.cpp`) — no Qt, no Vulkan — so it
 * runs anywhere the app builds, and is registered with CTest (`ctest -R project-file-check`).
 *
 *     PoseStudioProjectFileCheck                  run the checks
 *     PoseStudioProjectFileCheck --keep <folder>  ... and leave every file they write in <folder>
 *                                                 (to look at what the writers write)
 *
 * The scratch files otherwise go to a folder of this run's own under the OS temp directory,
 * removed when the run ends. Nothing in a DOCUMENT is a path of this machine: the sources a
 * project names are data to the codec, never opened, and are fixed strings here.
 *
 * Exit code = number of failed checks (0 = green; never 0 for a run in which no check ran).
 */

#include "posefile.h"
#include "projectfile.h"
#include "shademode.h" // kShadeModeCount: the view's checks walk the shading picker's rows

#include "checktool.h"
#include "materialvalues.h" // a material with every value set: shared with the material file's check

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/glm.hpp>
#include <iterator>
#include <limits>
#include <nlohmann/json.hpp>
#include <string>
#include <system_error>

using pose::ProjectCamera;
using pose::ProjectDocument;
using pose::ProjectEnvironment;
using pose::ProjectFigure;

namespace {

using checktool::check;

/// The folder every file of this run is written into: one of the run's own under the OS temp
/// directory (the platform's — no hardcoded /tmp), made in main() and removed when the run ends;
/// or the folder `--keep` names, which is left as it is (checktool::TempDir). A folder per RUN:
/// two runs at once (two build trees' test suites) never read each other's files, and no check
/// can pass on a file an earlier run left behind.
std::filesystem::path g_dir;

/// A scratch file's path as the codecs take one: UTF-8 (textfile.h), whatever the code page of
/// the system this runs on.
std::string path(const char* name) { return (g_dir / name).u8string(); }

/// The sources a project's document names. DATA to the codec — written and read back, never
/// opened — so they are fixed strings: the checks do not depend on where this machine keeps its
/// temp folder, or on what the account is called.
constexpr const char* kFigureSource = "C:/figures/hero.duf";
constexpr const char* kModelSource = "C:/props/model.obj";
constexpr const char* kHdriSource = "C:/hdri/studio.hdr";
constexpr const char* kBackdropSource = "C:/Backdrops/Bedrooms/Room 001.jpg";

bool vec3Equal(const glm::vec3& a, const glm::vec3& b) { return glm::all(glm::equal(a, b)); }
bool vec4Equal(const glm::vec4& a, const glm::vec4& b) { return glm::all(glm::equal(a, b)); }

/// Whether two floats are the same float, bit for bit (so that -0 is not 0, and a value that
/// came back a digit off is caught).
bool sameBits(float a, float b) {
    std::uint32_t x = 0, y = 0;
    std::memcpy(&x, &a, sizeof(x));
    std::memcpy(&y, &b, sizeof(y));
    return x == y;
}

bool sameRows(const pose::PoseRows& a, const pose::PoseRows& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].first != b[i].first || !sameBits(a[i].second.x, b[i].second.x) || !sameBits(a[i].second.y, b[i].second.y) ||
            !sameBits(a[i].second.z, b[i].second.z)) {
            return false;
        }
    }
    return true;
}

/// A fully-populated document: two figures (one rich, one at defaults), a
/// non-default environment and camera.
ProjectDocument makeDoc() {
    ProjectDocument doc;

    ProjectFigure f1;
    f1.source = kFigureSource;
    f1.pose.emplace_back("lShldrBend", glm::vec3(-40.0f, 0.0f, 3.2f));
    f1.pose.emplace_back("rShldrBend", glm::vec3(-40.0f, 0.0f, -3.2f));
    f1.pins.push_back("lHand");
    {
        pose::ProjectJoinedPin plain; // (both ends at their joints: written as the plain pair)
        plain.a = "lHand";
        plain.b = "rHand";
        f1.joinedPins.push_back(plain);
        pose::ProjectJoinedPin moved; // (a name with a blank in it; one PIN POINT moved up the forearm)
        moved.a = "Left Hand";
        moved.b = "rShin";
        moved.pointBoneA = "Left Forearm Twist";
        moved.pointOffsetA = glm::vec3(0.0123456789f, -0.0456f, 1.0e-4f);
        f1.joinedPins.push_back(moved);
    }
    // Two pieces attached to her (a hairstyle and an accessory beside it), in the order fitted —
    // the accessory with a material edit of its own.
    {
        pose::ProjectAttachment hairstyle;
        hairstyle.source = "C:/figures/Hair/Long Hair.duf";
        pose::ProjectAttachment sticks;
        sticks.source = "C:/figures/Hair/Hair Sticks.duf";
        pose::ProjectMaterial sticksWood;
        sticksWood.zone = "Sticks";
        sticksWood.params.baseColor = glm::vec3(0.3f, 0.12f, 0.05f);
        sticksWood.params.roughness = 0.35f;
        sticks.materials.push_back(sticksWood);
        f1.attachments = {hairstyle, sticks};
    }
    f1.rootBone = "hip";
    f1.rootTranslation = glm::vec3(0.0f, -0.31f, 0.12f);
    f1.translation = glm::vec3(0.5f, 0.0f, -1.25f);
    // A material edit on one zone (the Materials tab): every value off its default.
    pose::ProjectMaterial torso;
    torso.zone = "Torso";
    torso.params.baseColor = glm::vec3(0.8f, 0.55f, 0.4f);
    torso.params.opacity = 0.9f;
    torso.params.roughness = 0.35f;
    torso.params.metalness = 0.25f;
    torso.params.specular = 0.6f;
    torso.params.normalStrength = 2.5f;
    torso.params.translucency = 0.75f;
    torso.params.topCoat = 0.4f;
    torso.params.topCoatRoughness = 0.3f;
    torso.params.detailWeight = 0.45f;
    torso.params.detailTiles = 24.0f;
    torso.params.lobe1Roughness = 0.6f;
    torso.params.lobe2Roughness = 0.2f;
    torso.params.lobeRatio = 0.85f;
    // The canonical material's further channels, and two texture slots: a file and a cleared one.
    torso.params.ior = 1.33f;
    torso.params.specularColor = glm::vec3(0.9f, 0.8f, 0.7f);
    torso.params.anisotropy = 0.2f;
    torso.params.transmission = 0.3f;
    torso.params.transmissionColor = glm::vec3(0.2f, 0.9f, 0.3f);
    torso.params.thinWalled = true;
    torso.params.flipNormal = true; // (a DirectX-style normal map: read flipped)
    torso.params.transmissionRoughness = 0.125f;
    torso.params.subsurfaceRadius = 2.5f;
    torso.params.sheen = 0.4f;
    torso.params.coatIor = 1.7f;
    torso.params.thinFilm = 0.6f;
    torso.params.thinFilmThickness = 320.0f;
    torso.params.emission = 2.0f;
    torso.params.emissionColor = glm::vec3(1.0f, 0.5f, 0.25f);
    torso.params.bumpStrength = 1.75f;
    torso.params.uvTiling = glm::vec2(2.0f, 3.0f);
    torso.params.uvOffset = glm::vec2(0.25f, -0.5f);
    // THE SMOOTHING: the zone's faces shaded by angle (the Materials tab's Smooth by Angle).
    torso.params.smoothByAngle = true;
    torso.params.smoothAngle = 42.5f;
    // THE EYE (the Materials tab's list): the material hidden — object state a project carries.
    torso.params.hidden = true;
    torso.textures.push_back({"basecolor", "C:/textures/skin.png"});
    torso.textures.push_back({"cutout", ""});
    // Two overlays: a tattoo moved from where it was painted, with every color control off its
    // default, and a relief-only scar.
    pose::MaterialOverlay tattoo;
    tattoo.offset = glm::vec2(0.125f, -0.0625f);
    tattoo.rotation = -37.5f;
    tattoo.scale = 1.75f;
    tattoo.color = "C:/overlays/dragon.png";
    tattoo.name = "Dragon, left thigh";
    tattoo.opacityMap = "C:/overlays/dragon_mask.png";
    tattoo.blend = pose::OverlayBlend::SoftLight;
    tattoo.opacity = 0.8f;
    tattoo.tint = glm::vec3(0.9f, 0.5f, 0.25f);
    tattoo.brightness = 0.1f;
    tattoo.contrast = -0.2f;
    tattoo.gamma = 1.4f;
    tattoo.hue = -35.0f;
    tattoo.saturation = 0.3f;
    tattoo.gloss = 0.6f;
    tattoo.metallic = 0.75f;
    tattoo.metallicMap = "C:/overlays/dragon_gold.png";
    pose::MaterialOverlay scar;
    scar.enabled = false;
    scar.bump = "C:/overlays/scar_bump.png";
    scar.bumpStrength = -1.5f;
    scar.normal = "C:/overlays/scar_normal.png";
    scar.normalStrength = 2.0f;
    scar.displacement = "C:/overlays/scar_disp.png";
    scar.displacementStrength = 0.5f;
    // ... and a third as the tab adds one: empty.
    torso.params.overlays = {tattoo, scar, pose::MaterialOverlay()};
    f1.materials.push_back(torso);
    f1.rotation = glm::normalize(glm::vec4(0.0f, 0.7071068f, 0.0f, 0.7071068f));
    f1.scale = glm::vec3(1.5f, 2.25f, 0.75f);
    doc.figures.push_back(f1);

    ProjectFigure f2; // minimal: every field at its default
    f2.source = kModelSource;
    doc.figures.push_back(f2);

    // The environment: EVERY lighting dial off its default (checkRoundTrip compares the struct
    // whole: a dial added to LightingSettings and forgotten in the codec fails here once it is
    // moved off its default below — add the new dial's line with it).
    doc.environment.hdri = kHdriSource;
    pose::LightingSettings& ls = doc.environment.settings;
    ls.exposure = 0.9f;
    ls.diffuseIntensity = 0.875f;
    ls.specularIntensity = 0.625f;
    ls.ambientFill = 0.3125f;
    ls.keyIntensity = 1.4f;
    ls.environmentRotationDeg = -112.5f;
    ls.keyAzimuthDeg = 201.25f;
    ls.keyElevationDeg = 37.75f;
    ls.subsurface = 0.8125f;
    ls.rimIntensity = 0.4375f;
    ls.tonemap = false;
    ls.backdropMode = 2;
    ls.backdropBlur = 3.5f;
    ls.backdropBrightness = 0.375f;
    ls.domeRadius = 18.5f;
    ls.shadowsEnabled = false;
    ls.shadowIntensity = 0.5625f;
    ls.shadowSoftness = 0.6875f;
    ls.shadowReach = 7.25f;
    // … and the IMAGE BACKDROP's (the mode above is Dome: a document may keep a picture's dials
    // while showing another backdrop, and the picture is written with them).
    doc.environment.backdropImage = kBackdropSource;
    ls.backdropImageFit = 2;
    ls.backdropImageZoom = 137.5f;
    ls.backdropImageOffsetX = -12.25f;
    ls.backdropImageOffsetY = 8.5f;
    ls.backdropImageBrightness = 62.5f;
    ls.backdropImageContrast = 118.75f;
    ls.backdropImageSaturation = 43.25f;
    ls.backdropImageBlur = 27.5f;
    // … and the COLOR BACKDROP's (2026-12-14): the fill, the two colors, the gradient's angle,
    // centre and stops.
    ls.backdropColorFill = 2;
    ls.backdropColorR = 0.625f;
    ls.backdropColorG = 0.125f;
    ls.backdropColorB = 0.0625f;
    ls.backdropColor2R = 0.03125f;
    ls.backdropColor2G = 0.25f;
    ls.backdropColor2B = 0.75f;
    ls.backdropGradientAngle = 135.0f;
    ls.backdropGradientCenterX = 22.5f;
    ls.backdropGradientCenterY = 81.25f;
    ls.backdropGradientStart = 12.5f;
    ls.backdropGradientEnd = 87.5f;

    // Four light objects: a spotlight with every field off its default, an area light switched
    // off that casts no shadow, a sun, and one left as it is made.
    pose::SceneLight spot;
    spot.name = "Key, camera left";
    spot.kind = pose::LightKind::Spot;
    spot.position = glm::vec3(-1.25f, 2.5f, 1.75f);
    spot.turnDeg = -37.5f;
    spot.tiltDeg = 22.25f;
    spot.color = glm::vec3(1.0f, 0.5f, 0.125f);
    spot.temperatureK = 3200.0f;
    spot.intensity = 12.5f;
    spot.radius = 0.125f;
    spot.coneDeg = 35.0f;
    spot.blend = 0.375f;
    pose::SceneLight soft;
    soft.name = "Softbox";
    soft.kind = pose::LightKind::Area;
    soft.enabled = false;
    soft.castShadow = false;
    soft.width = 1.5f;
    soft.height = 0.625f;
    pose::SceneLight sun;
    sun.kind = pose::LightKind::Sun;
    sun.sunAngleDeg = 0.5f;
    doc.lights = {spot, soft, sun, pose::SceneLight()};

    // The cartoon renderer's settings: a style with every kind of value moved off its default.
    doc.toon = pose::toonPreset(7); // (Pencil Sketch: a pattern, the paper background, three colors)
    doc.toon.cartoon = 0.625f;
    doc.toon.steps = 3.0f;
    doc.toon.lineWidth = 2.5f;
    doc.toon.glow = 0.25f;
    doc.toon.lines = false;
    doc.toon.boldFeatures = 0.25f;
    doc.toon.featureLines = 0.75f;
    doc.toon.featureWidth = 2.5f;
    doc.toon.patternAngle = 120.0f;
    doc.toon.irisCustom = true;
    doc.toon.irisColor = glm::vec3(0.125f, 0.5f, 0.25f);

    doc.camera.target = glm::vec3(0.1f, 1.2f, -0.3f);
    doc.camera.yaw = 0.61f;
    doc.camera.pitch = -0.22f;
    doc.camera.distance = 4.25f;
    doc.camera.ortho = true;
    return doc;
}

/// Writes a check's input file. A file that could not be written is a FAIL of its own: the check
/// that reads it must not pass, or fail, on what is not there.
void writeText(const std::string& path, const std::string& text) {
    std::ofstream out(std::filesystem::u8path(path), std::ios::binary);
    out << text;
    out.close();
    if (out.fail()) {
        check(false, ("could not write the check's own input file " + path).c_str());
    }
}

/// The whole of a file as it lies on disk (no newline translation); "" where it cannot be read.
std::string fileBytes(const std::string& path) {
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

/// How many files a save left behind in the run's folder (and one level below): the temporary
/// file a save writes beside its target is `<name>.saving-<hex>` (textfile.h).
int leftoverTemporaries() {
    int             count = 0;
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it(g_dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().filename().u8string().find(".saving-") != std::string::npos) {
            ++count;
        }
    }
    return count;
}

void checkRoundTrip() {
    const ProjectDocument in = makeDoc();
    check(pose::writeProjectFile(path("roundtrip.pss"), in), "write");

    ProjectDocument out;
    std::string error;
    if (!pose::readProjectFile(path("roundtrip.pss"), out, error)) {
        std::printf("  read error: %s\n", error.c_str());
    }
    check(pose::readProjectFile(path("roundtrip.pss"), out, error), "read round-trip");

    check(out.figures.size() == 2, "figure count");
    if (out.figures.size() != 2) {
        return;
    }
    const ProjectFigure& a = in.figures[0];
    const ProjectFigure& b = out.figures[0];
    check(a.source == b.source, "f1 source");
    check(b.pose.size() == 2 && b.pose[0].first == a.pose[0].first &&
              vec3Equal(b.pose[0].second, a.pose[0].second) &&
              b.pose[1].first == a.pose[1].first && vec3Equal(b.pose[1].second, a.pose[1].second),
          "f1 pose rows");
    check(b.pins.size() == 1 && b.pins[0] == "lHand", "f1 pins");
    check(b.joinedPins.size() == 2 && b.joinedPins[0].a == "lHand" && b.joinedPins[0].b == "rHand" &&
              b.joinedPins[1].a == "Left Hand" && b.joinedPins[1].b == "rShin",
          "f1 joined pins (the pairs, in order)");
    check(b.joinedPins.size() == 2 && b.joinedPins[0].pointBoneA.empty() && b.joinedPins[0].pointBoneB.empty() &&
              b.joinedPins[1].pointBoneA == "Left Forearm Twist" && vec3Equal(b.joinedPins[1].pointOffsetA, a.joinedPins[1].pointOffsetA) &&
              b.joinedPins[1].pointBoneB.empty(),
          "f1 joined pins: a moved pin point comes back on its bone with its offset, an unmoved one at its joint");
    check(b.attachments.size() == 2 && b.attachments[0].source == a.attachments[0].source &&
              b.attachments[1].source == a.attachments[1].source && b.attachments[0].materials.empty(),
          "f1 attachments (the files fitted onto her, in order)");
    check(b.attachments.size() == 2 && b.attachments[1].materials.size() == 1 && b.attachments[1].materials[0].zone == "Sticks" &&
              b.attachments[1].materials[0].params == a.attachments[1].materials[0].params,
          "f1 an attachment's material edit (every value)");
    check(b.rootBone == "hip" && vec3Equal(b.rootTranslation, a.rootTranslation),
          "f1 root bone + translation");
    check(vec3Equal(b.translation, a.translation), "f1 translation");
    check(vec4Equal(b.rotation, a.rotation), "f1 rotation (quaternion)");
    check(vec3Equal(b.scale, a.scale), "f1 scale");
    check(b.materials.size() == 1 && b.materials[0].zone == "Torso" && b.materials[0].params == a.materials[0].params,
          "f1 material override (every value)");
    check(b.materials.size() == 1 && b.materials[0].textures.size() == 2 && b.materials[0].textures[0].slot == "basecolor" &&
              b.materials[0].textures[0].source == "C:/textures/skin.png" && b.materials[0].textures[1].slot == "cutout" &&
              b.materials[0].textures[1].source.empty(),
          "f1 material texture slots (a file and a cleared slot)");
    check(b.materials.size() == 1 && b.materials[0].params.overlays.size() == 3 &&
              b.materials[0].params.overlays[0].name == "Dragon, left thigh" && b.materials[0].params.overlays[1].name.empty() &&
              b.materials[0].params.overlays[0].opacityMap == "C:/overlays/dragon_mask.png" && b.materials[0].params.overlays[1].opacityMap.empty() &&
              b.materials[0].params.overlays[0].metallic == 0.75f && b.materials[0].params.overlays[0].metallicMap == "C:/overlays/dragon_gold.png" &&
              b.materials[0].params.overlays[1].metallic == 0.0f &&
              b.materials[0].params.overlays[2] == pose::MaterialOverlay() &&
              b.materials[0].params.overlays == a.materials[0].params.overlays &&
              b.materials[0].params.overlays[0].blend == pose::OverlayBlend::SoftLight && !b.materials[0].params.overlays[1].enabled &&
              b.materials[0].params.overlays[0].offset == glm::vec2(0.125f, -0.0625f) &&
              b.materials[0].params.overlays[0].rotation == -37.5f && b.materials[0].params.overlays[0].scale == 1.75f &&
              b.materials[0].params.overlays[1].offset == glm::vec2(0.0f) && b.materials[0].params.overlays[1].rotation == 0.0f &&
              b.materials[0].params.overlays[1].scale == 1.0f,
          "f1 overlays (a tattoo's name, opacity map, metal, place, turn, size and color controls, a disabled relief-only scar, an empty one, in order)");

    check(b.materials.size() == 1 && b.materials[0].names("smoothByAngle") && b.materials[0].names("smoothAngle") &&
              b.materials[0].params.smoothByAngle && b.materials[0].params.smoothAngle == 42.5f,
          "f1 smoothing (by angle, 42.5 degrees — and the file SAYS so)");
    check(b.materials.size() == 1 && b.materials[0].params.flipNormal && b.materials[0].names("flipNormal"),
          "f1 Flip Normal rides the round trip (and the file SAYS so)");
    check(b.materials.size() == 1 && b.materials[0].params.hidden && b.materials[0].names("hidden"),
          "f1 a hidden material rides the round trip (the list's eye, and the file SAYS so)");

    const ProjectFigure& c = out.figures[1];
    check(c.source == kModelSource && c.pose.empty() && c.pins.empty() && c.joinedPins.empty() && c.attachments.empty() && c.materials.empty() &&
              c.rootBone.empty() && vec3Equal(c.translation, glm::vec3(0.0f)) &&
              vec3Equal(c.scale, glm::vec3(1.0f)) &&
              vec4Equal(c.rotation, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)),
          "f2 defaults");

    check(out.environment.hdri == kHdriSource, "environment hdri");
    check(out.environment.backdropImage == kBackdropSource, "the image backdrop's picture");
    check(out.environment.settings.backdropImageFit == 2 && out.environment.settings.backdropImageZoom == 137.5f &&
              out.environment.settings.backdropImageBlur == 27.5f,
          "the image backdrop's fit and dials");
    check(out.environment.settings.backdropColorFill == 2 && out.environment.settings.backdropColor2B == 0.75f &&
              out.environment.settings.backdropGradientAngle == 135.0f &&
              out.environment.settings.backdropGradientCenterY == 81.25f && out.environment.settings.backdropGradientEnd == 87.5f,
          "the color backdrop's fill, colors and gradient");
    const pose::LightingSettings& ls = out.environment.settings;
    check(ls.exposure == 0.9f && ls.keyIntensity == 1.4f && !ls.tonemap && !ls.shadowsEnabled && ls.backdropMode == 2,
          "environment settings (incl. the bool dials and the backdrop's mode)");
    check(ls == in.environment.settings && ls != pose::LightingSettings(),
          "... every lighting dial, compared whole");
    {
        // (… which compares a dial only if the document moved it: every one of the settings' own
        // tables must be off its default there.)
        const pose::LightingSettings fresh;
        bool                         allMoved = true;
        for (const pose::LightingChoice& dial : pose::kLightingChoices) {
            allMoved = allMoved && in.environment.settings.*dial.member != fresh.*dial.member;
        }
        for (const pose::LightingFloat& dial : pose::kLightingFloats) {
            allMoved = allMoved && in.environment.settings.*dial.member != fresh.*dial.member;
        }
        for (const pose::LightingSwitch& dial : pose::kLightingSwitches) {
            allMoved = allMoved && in.environment.settings.*dial.member != fresh.*dial.member;
        }
        check(allMoved, "... and the document moves every dial of the settings' tables off its default");
    }

    check(out.toon == in.toon && out.toon != pose::ToonSettings() && out.toon.pattern == 2 && out.toon.paperBackground &&
              !out.toon.lines && out.toon.steps == 3.0f && out.toon.lineWidth == 2.5f,
          "the cartoon renderer's settings (every scalar, the three colors, the pattern, both switches)");
    check(out.toon.boldFeatures == 0.25f && out.toon.featureLines == 0.75f && out.toon.featureWidth == 2.5f &&
              out.toon.patternAngle == 120.0f,
          "... the feature lines, their width, the bold features and the pattern's angle among them");
    check(out.toon.irisCustom && out.toon.irisColor == glm::vec3(0.125f, 0.5f, 0.25f), "... and the iris's set color, with its switch");
    check(out.lights.size() == 4 && out.lights == in.lights && out.lights[0].kind == pose::LightKind::Spot &&
              out.lights[0].name == "Key, camera left" && out.lights[0].position == glm::vec3(-1.25f, 2.5f, 1.75f) &&
              out.lights[0].turnDeg == -37.5f && out.lights[0].tiltDeg == 22.25f &&
              out.lights[0].color == glm::vec3(1.0f, 0.5f, 0.125f) && out.lights[0].temperatureK == 3200.0f &&
              out.lights[0].intensity == 12.5f &&
              out.lights[0].radius == 0.125f && out.lights[0].coneDeg == 35.0f && out.lights[0].blend == 0.375f &&
              out.lights[1].kind == pose::LightKind::Area && !out.lights[1].enabled && !out.lights[1].castShadow &&
              out.lights[1].width == 1.5f && out.lights[1].height == 0.625f &&
              out.lights[2].kind == pose::LightKind::Sun && out.lights[2].sunAngleDeg == 0.5f &&
              out.lights[3] == pose::SceneLight(),
          "lights (a spotlight's every field, its temperature too, an area light switched off, a sun, a default one, in order)");

    const ProjectCamera& cam = out.camera;
    check(vec3Equal(cam.target, glm::vec3(0.1f, 1.2f, -0.3f)) && cam.yaw == 0.61f &&
              cam.pitch == -0.22f && cam.distance == 4.25f && cam.ortho,
          "camera framing");
}

void checkRejections() {
    ProjectDocument d;
    std::string error;

    writeText(path("bad.json"), "{ this is not json");
    check(!pose::readProjectFile(path("bad.json"), d, error) && !error.empty(),
          "bad JSON rejected with an error");

    writeText(path("marker.json"),
              R"({"format":"other.app","version":1,"figures":[],"environment":{"settings":{}},"camera":{}})");
    check(!pose::readProjectFile(path("marker.json"), d, error), "wrong marker rejected");

    writeText(path("v2.json"),
              R"({"format":"posestudio.project","version":2,"figures":[],"environment":{"settings":{}},"camera":{}})");
    check(!pose::readProjectFile(path("v2.json"), d, error), "higher version rejected");

    check(!pose::readProjectFile(path("nosuchfile.pss"), d, error), "missing file rejected");

    // Absent top-level sections are optional (defaults apply) — the rejection list is
    // missing file / bad JSON / wrong marker / higher version / non-finite values.
    writeText(path("bare.json"), R"({"format":"posestudio.project","version":1})");
    d = ProjectDocument();
    check(pose::readProjectFile(path("bare.json"), d, error) && d.figures.empty(),
          "absent sections fall back to defaults");
    check(d.toon == pose::ToonSettings(), "a project without cartoon settings has the defaults");

    // The cartoon settings: a value out of its range is brought into it, a key this version does
    // not know is passed over, a value of the wrong type rejects the file.
    writeText(path("cartoon.json"),
              R"({"format":"posestudio.project","version":1,"cartoon":{"cartoon":7.5,"steps":2.4,"lineWidth":-3,"someLaterSetting":1,"paper":[0.25,0.5,0.75]}})");
    d = ProjectDocument();
    check(pose::readProjectFile(path("cartoon.json"), d, error) && d.toon.cartoon == 1.0f && d.toon.steps == 2.0f &&
              d.toon.lineWidth == 0.25f && d.toon.paper == glm::vec3(0.25f, 0.5f, 0.75f) &&
              d.toon.shadowStrength == pose::ToonSettings().shadowStrength,
          "cartoon settings: out-of-range values brought in, unknown keys ignored, the rest at their defaults");
    writeText(path("cartoonpencil.json"),
              R"({"format":"posestudio.project","version":1,"cartoon":{"pattern":3,"patternAngle":400,"featureWidth":0.01,"featureLines":0.5}})");
    d = ProjectDocument();
    check(pose::readProjectFile(path("cartoonpencil.json"), d, error) && d.toon.pattern == 3 && d.toon.patternAngle == 180.0f &&
              d.toon.featureWidth == 0.25f && d.toon.featureLines == 0.5f,
          "cartoon settings: the pencil pattern is read, its angle and the feature width kept in range");
    writeText(path("cartoonpattern.json"), R"({"format":"posestudio.project","version":1,"cartoon":{"pattern":9}})");
    d = ProjectDocument();
    check(pose::readProjectFile(path("cartoonpattern.json"), d, error) && d.toon.pattern >= 0 && d.toon.pattern <= 3,
          "... and a pattern this version does not know is brought to one it does");
    {
        // The Pencil Drawing style, whole, through a file.
        ProjectDocument pencil;
        pencil.toon = pose::toonPreset(10);
        ProjectDocument back;
        check(pose::writeProjectFile(path("pencil.pss"), pencil) && pose::readProjectFile(path("pencil.pss"), back, error) &&
                  back.toon == pencil.toon && back.toon.pattern == 3 && back.toon != pose::ToonSettings(),
              "the Pencil Drawing style survives a round trip");
    }
    writeText(path("cartooniris.json"), R"({"format":"posestudio.project","version":1,"cartoon":{"irisCustom":true,"irisColor":[2.0,0.5,-1.0]}})");
    d = ProjectDocument();
    check(pose::readProjectFile(path("cartooniris.json"), d, error) && d.toon.irisCustom && d.toon.irisColor == glm::vec3(1.0f, 0.5f, 0.0f),
          "cartoon settings: a set iris color is read, kept in range");
    check(pose::toonPresetOf(d.toon) == 0 && pose::toonStyle(5, d.toon).irisCustom &&
              pose::toonStyle(5, d.toon).irisColor == d.toon.irisColor && pose::toonPresetOf(pose::toonStyle(5, d.toon)) == 5,
          "... and is the character's, not a style's: a style keeps it, and is still that style");
    writeText(path("cartoonirisbad.json"), R"({"format":"posestudio.project","version":1,"cartoon":{"irisCustom":"yes"}})");
    check(!pose::readProjectFile(path("cartoonirisbad.json"), d, error), "... and a malformed switch rejects the file");
    writeText(path("cartoonbad.json"), R"({"format":"posestudio.project","version":1,"cartoon":{"cartoon":"very"}})");
    check(!pose::readProjectFile(path("cartoonbad.json"), d, error) && !error.empty(), "a malformed cartoon entry rejects the file");
}

/// A REJECTED FILE'S ERROR SAYS WHERE: which entry, by its number and its name, and which value
/// — a project of twenty figures edited by hand used to answer "malformed figure entry".
void checkErrorsSayWhere() {
    ProjectDocument d;
    std::string     error;
    const auto      has = [&](const char* part) { return error.find(part) != std::string::npos; };
    const auto      rejected = [&](const char* name, const char* body) {
        writeText(path(name), std::string(R"({"format":"posestudio.project","version":1,)") + body + "}");
        error.clear();
        return !pose::readProjectFile(path(name), d, error);
    };
    check(rejected("where1.json", R"("figures":[{"source":"/a.duf"},{"source":"/b.duf","pose":[["hip",1,2,3],["chest",1,"two",3]]}])") &&
              has("figure entry 2 of 2") && has("/b.duf") && has("pose row 2"),
          "error: a bad pose row names its figure's number, its source and the row");
    check(rejected("where2.json", R"("figures":[{"pose":[]}])") && has("figure entry 1 of 1") && has("source"),
          "error: a figure with no source says so");
    check(rejected("where3.json", R"("figures":[{"source":"/a.duf","materials":[{"zone":"Torso"},{"zone":"Face","roughness":"matte"}]}])") &&
              has("material entry 2") && has("\"Face\"") && has("\"roughness\""),
          "error: a bad material value names its entry, its zone and the value");
    check(rejected("where3b.json", R"("figures":[{"source":"/a.duf","materials":[{"zone":"Arms","overlays":[{},{"opacity":"half"}]}]}])") &&
              has("material entry 1") && has("\"Arms\"") && has("overlays[1].opacity"),
          "error: ... and an overlay's by its place in the stack");
    check(rejected("where4.json", R"("figures":[{"source":"/a.duf","transform":{"scale":[1,1]}}])") && has("\"scale\""),
          "error: a bad transform names the part");
    check(rejected("where5.json", R"("lights":[{"name":"Key"},{"name":"Rim","coneDeg":"wide"}])") && has("light entry 2 of 2") &&
              has("\"Rim\"") && has("\"coneDeg\""),
          "error: a bad light value names the light's number, its name and the value");
    check(rejected("where6.json", R"("environment":{"settings":{"exposure":"bright"}})") && has("environment") && has("\"exposure\""),
          "error: a bad lighting dial is named");
    check(rejected("where7.json", R"("environment":{"settings":{"tonemap":1}})") && has("\"tonemap\""),
          "error: ... a switch that is no true or false too");
    check(rejected("where7b.json", R"("environment":{"backdropImage":7,"settings":{}})") && has("environment") &&
              has("\"backdropImage\""),
          "error: a backdrop picture that is no path is named");
    check(rejected("where7c.json", R"("environment":{"settings":{"backdropImageFit":"wide"}})") && has("\"backdropImageFit\""),
          "error: ... and a fit that is no number");
    check(rejected("where7d.json", R"("environment":{"settings":{"backdropColorFill":"radial"}})") &&
              has("\"backdropColorFill\""),
          "error: ... and a color fill that is no number");
    check(rejected("where8.json", R"("camera":{"distance":"far"})") && has("camera") && has("\"distance\""),
          "error: a bad camera value is named");
    check(rejected("where9.json", R"("cartoon":{"lineWidth":"thick"})") && has("cartoon") && has("\"lineWidth\""),
          "error: a bad cartoon setting is named");
    error.clear();
    check(!pose::readProjectFile(path("nosuchfile.pss"), d, error) && error.rfind("file not found: ", 0) == 0,
          "error: a file that is not there is \"file not found\"");
}

/// THE WRITERS (textfile.h): a save replaces the file in ONE step by the whole new text, or
/// leaves what was there — a stream opened on the file itself emptied it before a word was
/// written, and reported a save to a full disk as a success.
void checkSaving() {
    std::string error;

    // Over a file that is there: the new document, whole, and nothing left beside it.
    ProjectDocument first = makeDoc();
    ProjectDocument second;
    second.camera.distance = 9.5f;
    ProjectDocument back;
    check(pose::writeProjectFile(path("over.pss"), first) && pose::writeProjectFile(path("over.pss"), second) &&
              pose::readProjectFile(path("over.pss"), back, error) && back.figures.empty() && back.camera.distance == 9.5f,
          "save: a project saved over another replaces it");
    pose::PoseRows rows = {{"lShin", glm::vec3(60.0f, 0.0f, 0.0f)}};
    pose::PoseRows other = {{"rShin", glm::vec3(30.0f, 0.0f, 0.0f)}, {"hip", glm::vec3(1.0f, 2.0f, 3.0f)}};
    pose::PoseRows poseBack;
    check(pose::writePoseFile(path("over.pose"), other) && pose::writePoseFile(path("over.pose"), rows) &&
              pose::readPoseFile(path("over.pose"), poseBack) && sameRows(poseBack, rows),
          "save: a pose saved over another replaces it");
    check(leftoverTemporaries() == 0, "save: no temporary file is left beside a saved file");

    // A save that cannot be made says so, and makes nothing: a folder that is not there ...
    std::error_code ec;
    check(!pose::writeProjectFile(path("nosuchfolder/scene.pss"), first) && !pose::writePoseFile(path("nosuchfolder/a.pose"), rows) &&
              !std::filesystem::exists(g_dir / "nosuchfolder", ec),
          "save: into a folder that is not there fails, and makes nothing");
    // ... and a FOLDER of the target's own name: the text is written beside it, cannot take its
    // place, and is removed again.
    std::filesystem::create_directory(g_dir / "taken.pss", ec);
    std::filesystem::create_directory(g_dir / "taken.pose", ec);
    check(!pose::writeProjectFile(path("taken.pss"), first) && std::filesystem::is_directory(g_dir / "taken.pss", ec) &&
              std::filesystem::is_empty(g_dir / "taken.pss", ec) && !pose::writePoseFile(path("taken.pose"), rows) &&
              std::filesystem::is_directory(g_dir / "taken.pose", ec) && leftoverTemporaries() == 0,
          "save: where the target cannot be replaced the save fails, the target stays, and no temporary file is left");

    // A NUMBER THAT IS NOT FINITE is not written: the serializer would write `null` (the pose
    // writer "nan"), the reader refuses that with the whole file — and the file that was there
    // is left, byte for byte.
    check(pose::writeProjectFile(path("kept.pss"), first), "save: (a project to keep)");
    const std::string kept = fileBytes(path("kept.pss"));
    const float       notANumber = std::numeric_limits<float>::quiet_NaN();
    const float       infinite = std::numeric_limits<float>::infinity();
    ProjectDocument   badCamera = first;
    badCamera.camera.yaw = notANumber;
    ProjectDocument badPose = first;
    badPose.figures[0].pose[0].second.y = infinite;
    ProjectDocument badMaterial = first;
    badMaterial.figures[0].materials[0].params.roughness = notANumber;
    ProjectDocument badScale = first;
    badScale.figures[1].scale.z = -infinite;
    ProjectDocument badLight = first;
    badLight.lights[0].intensity = notANumber;
    check(!kept.empty() && !pose::writeProjectFile(path("kept.pss"), badCamera) && !pose::writeProjectFile(path("kept.pss"), badPose) &&
              !pose::writeProjectFile(path("kept.pss"), badMaterial) && !pose::writeProjectFile(path("kept.pss"), badScale) &&
              !pose::writeProjectFile(path("kept.pss"), badLight) && fileBytes(path("kept.pss")) == kept,
          "save: a project with a value that is no finite number is not written, and the file that was there is left");
    // ... and the writer says WHY, and where, for the Save box (a refusal of the DOCUMENT); a
    // file that cannot be written leaves the reason empty (the caller knows the path).
    std::string whyCamera = "stale";
    std::string whyPose;
    std::string whyFolder = "stale";
    std::string whySaved = "stale";
    check(!pose::writeProjectFile(path("kept.pss"), badCamera, &whyCamera) && whyCamera.find("/camera/yaw") != std::string::npos &&
              whyCamera.find("finite") != std::string::npos && !pose::writeProjectFile(path("kept.pss"), badPose, &whyPose) &&
              whyPose.find("/figures/0/pose/0") != std::string::npos,
          "save: the refusal's reason names the value that is not finite (the camera's yaw, a pose row)");
    check(!pose::writeProjectFile(path("nosuchfolder/scene.pss"), first, &whyFolder) && whyFolder.empty() &&
              pose::writeProjectFile(path("kept.pss"), first, &whySaved) && whySaved.empty() && fileBytes(path("kept.pss")) == kept,
          "save: a file that cannot be written gives no reason (it is the path's), and neither does a save that is made");
    check(pose::writeProjectFile(path("kept.pss"), first) && fileBytes(path("kept.pss")) == kept,
          "save: ... and the same document writes the same bytes again");
    check(pose::writePoseFile(path("kept.pose"), other), "save: (a pose to keep)");
    const std::string keptPose = fileBytes(path("kept.pose"));
    pose::PoseRows    badRows = {{"lShin", glm::vec3(60.0f, notANumber, 0.0f)}};
    pose::PoseRows    badRows2 = {{"lShin", glm::vec3(60.0f, 0.0f, 0.0f)}, {"@trans:hip", glm::vec3(infinite, 0.0f, 0.0f)}};
    check(!keptPose.empty() && !pose::writePoseFile(path("kept.pose"), badRows) && !pose::writePoseFile(path("kept.pose"), badRows2) &&
              fileBytes(path("kept.pose")) == keptPose,
          "save: a pose with a value that is no finite number is not written, and the file that was there is left");

    // A PATH IS UTF-8, whatever the system's code page: a folder named in two scripts at once
    // (no single code page spells both). The codecs are given the path as UTF-8 bytes; the folder
    // is looked for by its native name.
    const std::string           folderName = "caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC \xCE\xB1"; // (café, two CJK characters, a Greek alpha)
    const std::filesystem::path folder = g_dir / std::filesystem::u8path(folderName);
    std::filesystem::create_directory(folder, ec);
    const std::string project = (folder / "scene.pss").u8string();
    const std::string poseFile = (folder / "stand.pose").u8string();
    const bool        wroteProject = pose::writeProjectFile(project, first);
    const bool        wrotePose = pose::writePoseFile(poseFile, rows);
    check(wroteProject && std::filesystem::is_regular_file(folder / "scene.pss", ec) && pose::readProjectFile(project, back, error) &&
              back.figures.size() == 2 && back.lights == first.lights,
          "path: a project in a folder no single code page can name is written there and read back");
    check(wrotePose && std::filesystem::is_regular_file(folder / "stand.pose", ec) && pose::readPoseFile(poseFile, poseBack) &&
              sameRows(poseBack, rows),
          "path: ... and a pose file likewise");
}

void checkForwardCompatibility() {
    writeText(path("future.json"),
              R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf",
                  "pose":[["hip",1.0,2.0,3.0]],"mysteryField":{"a":1},"pins":[],
                  "materials":[{"zone":"Torso","roughness":0.4,"futureKey":1,"textures":[{"slot":"glow","source":"x.png"},{"slot":"normal","source":"n.png"}]}]}],
                 "environment":{"hdri":"","settings":{"exposure":0.5,"futureDial":42}},
                 "camera":{"target":[0,1,0],"yaw":0.1,"pitch":0.2,"distance":3.0,"orthographic":false,
                           "fovDeg":60},"topLevelUnknown":[1,2,3]})");
    ProjectDocument d;
    std::string error;
    check(pose::readProjectFile(path("future.json"), d, error), "unknown fields ignored");
    check(d.figures.size() == 1 && d.figures[0].pose.size() == 1 &&
              vec3Equal(d.figures[0].pose[0].second, glm::vec3(1.0f, 2.0f, 3.0f)) &&
              d.environment.settings.exposure == 0.5f && d.camera.distance == 3.0f,
          "known values survive");
    // (An older project names no image backdrop: none, its dials at their defaults — it opens with
    // the backdrop as it was saved, never an Image mode it did not have.)
    check(d.environment.backdropImage.empty() && d.environment.settings.backdropImageFit == 0 &&
              d.environment.settings.backdropImageZoom == 100.0f && d.environment.settings.backdropMode == 0,
          "a project from before image backdrops has none, its dials at their defaults");
    check(d.environment.settings.backdropColorFill == 0 &&
              d.environment.settings.backdropColorR == pose::LightingSettings().backdropColorR &&
              d.environment.settings.backdropGradientEnd == 100.0f,
          "... nor color backdrop dials: those at their defaults too");
    // (Joined pins: a file from before there were any names none; one that is no pair of names
    // rejects the file, as a pin that is no name does.)
    check(d.figures.size() == 1 && d.figures[0].joinedPins.empty(), "a figure that names no joined pins has none");
    // (Attachments: a file from before 2026-12-18 has none; a list that holds something that is
    // no fitted file — or an attachment's material that is no material — rejects the file, as a
    // joined pin that is no pair does.)
    check(d.figures.size() == 1 && d.figures[0].attachments.empty(), "a figure that names no attachments has none");
    for (const char* attachments : {R"("attachments":"/hair.duf")", R"("attachments":["/hair.duf"])",
                                    R"("attachments":[{"source":7}])",
                                    R"("attachments":[{"source":"/hair.duf","materials":[{"zone":"Hair","roughness":"x"}]}])"}) {
        writeText(path("badattach.json"), std::string(R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf","pins":[],)") +
                                              attachments +
                                              R"(}],"environment":{"hdri":"","settings":{}},"camera":{"target":[0,1,0],"yaw":0.1,"pitch":0.2,"distance":3.0}})");
        ProjectDocument bad;
        std::string     why;
        check(!pose::readProjectFile(path("badattach.json"), bad, why) && why.find("attachment") != std::string::npos,
              std::string("attachments that are no list of fitted files reject the file, saying so (") + attachments + ")");
    }
    {
        writeText(path("badjoin.json"),
                  R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf","pins":[],"joinedPins":[["lHand"]]}],
                     "environment":{"hdri":"","settings":{}},"camera":{"target":[0,1,0],"yaw":0.1,"pitch":0.2,"distance":3.0}})");
        ProjectDocument bad;
        std::string     why;
        check(!pose::readProjectFile(path("badjoin.json"), bad, why) && !why.empty(), "a joined pin that is no pair of names rejects the file");
        writeText(path("goodjoin.json"),
                  R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf","pins":[],"joinedPins":[["lHand","rHand"]]}],
                     "environment":{"hdri":"","settings":{}},"camera":{"target":[0,1,0],"yaw":0.1,"pitch":0.2,"distance":3.0}})");
        ProjectDocument good;
        check(pose::readProjectFile(path("goodjoin.json"), good, why) && good.figures.size() == 1 && good.figures[0].joinedPins.size() == 1 &&
                  good.figures[0].joinedPins[0].b == "rHand" && good.figures[0].joinedPins[0].pointBoneA.empty(),
              "... and the same file with the pair whole reads it");
        // A pin with a moved PIN POINT is an object: its joints and the point's bone and offset.
        writeText(path("pointjoin.json"),
                  R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf","pins":[],"joinedPins":[
                       {"joints":["lHand","rHand"],"pointB":{"bone":"rForearmTwist","offset":[0.01,-0.02,0.03]}}]}],
                     "environment":{"hdri":"","settings":{}},"camera":{"target":[0,1,0],"yaw":0.1,"pitch":0.2,"distance":3.0}})");
        ProjectDocument pointed;
        check(pose::readProjectFile(path("pointjoin.json"), pointed, why) && pointed.figures.size() == 1 &&
                  pointed.figures[0].joinedPins.size() == 1 && pointed.figures[0].joinedPins[0].a == "lHand" &&
                  pointed.figures[0].joinedPins[0].pointBoneA.empty() && pointed.figures[0].joinedPins[0].pointBoneB == "rForearmTwist" &&
                  vec3Equal(pointed.figures[0].joinedPins[0].pointOffsetB, glm::vec3(0.01f, -0.02f, 0.03f)),
              "a joined pin written with a pin point reads it: the bone and the offset, the other end at its joint");
        writeText(path("badpoint.json"),
                  R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf","pins":[],"joinedPins":[
                       {"joints":["lHand","rHand"],"pointA":{"bone":"rForearmTwist","offset":[0.01,"x",0.03]}}]}],
                     "environment":{"hdri":"","settings":{}},"camera":{"target":[0,1,0],"yaw":0.1,"pitch":0.2,"distance":3.0}})");
        ProjectDocument badPoint;
        check(!pose::readProjectFile(path("badpoint.json"), badPoint, why) && !why.empty(),
              "a pin point whose offset is no three numbers rejects the file");
    }
    // (A zone that says nothing of its smoothing — a project from before there was one — is
    // marked so: the loader then leaves the zone what the import gives it.)
    check(d.figures.size() == 1 && d.figures[0].materials.size() == 1 && !d.figures[0].materials[0].names("smoothByAngle") &&
              !d.figures[0].materials[0].params.smoothByAngle,
          "a zone without a smoothing is read as not saying");
    check(d.figures.size() == 1 && d.figures[0].materials.size() == 1 && !d.figures[0].materials[0].names("hidden") &&
              !d.figures[0].materials[0].params.hidden,
          "a material a project says nothing of the eye of is shown (every project saved before the list had one)");
    check(d.figures[0].materials.size() == 1 && d.figures[0].materials[0].zone == "Torso" &&
              d.figures[0].materials[0].params.roughness == 0.4f &&
              d.figures[0].materials[0].params.metalness == 0.0f && // absent: the default
              d.figures[0].materials[0].textures.size() == 1 && d.figures[0].materials[0].textures[0].slot == "normal", // an unknown slot left out
          "a partial material entry reads with defaults");
    // (Flip Normal: a zone that does not say reads as an OpenGL-style map, and is marked as not
    // saying — an opened project then leaves the zone the convention its import gave it.)
    check(d.figures[0].materials.size() == 1 && !d.figures[0].materials[0].params.flipNormal && !d.figures[0].materials[0].names("flipNormal"),
          "Flip Normal is off, and not named, where a file does not say");

    // Overlays from a later version: an unknown key is ignored, an unknown blend keeps the
    // default (Multiply), absent controls keep theirs; a malformed one rejects the file.
    writeText(path("overlays.json"),
              R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf",
                  "materials":[{"zone":"Face","overlays":[{"color":"lips.png","blend":"glitter","opacity":0.5,"sparkle":3},
                                                          {"bump":"scar.png"}]}]}]})");
    d = ProjectDocument();
    check(pose::readProjectFile(path("overlays.json"), d, error) && d.figures.size() == 1 && d.figures[0].materials.size() == 1 &&
              d.figures[0].materials[0].params.overlays.size() == 2 &&
              d.figures[0].materials[0].params.overlays[0].color == "lips.png" &&
              d.figures[0].materials[0].params.overlays[0].blend == pose::OverlayBlend::Multiply &&
              d.figures[0].materials[0].params.overlays[0].opacity == 0.5f &&
              d.figures[0].materials[0].params.overlays[0].gamma == 1.0f && d.figures[0].materials[0].params.overlays[0].enabled &&
              d.figures[0].materials[0].params.overlays[0].offset == glm::vec2(0.0f) &&
              d.figures[0].materials[0].params.overlays[0].rotation == 0.0f && d.figures[0].materials[0].params.overlays[0].scale == 1.0f &&
              d.figures[0].materials[0].params.overlays[0].metallic == 0.0f && d.figures[0].materials[0].params.overlays[0].metallicMap.empty() &&
              d.figures[0].materials[0].params.overlays[0].name.empty() && d.figures[0].materials[0].params.overlays[0].opacityMap.empty() &&
              d.figures[0].materials[0].params.overlays[1].bump == "scar.png" &&
              d.figures[0].materials[0].params.overlays[1].bumpStrength == 1.0f,
          "overlays read with defaults (an unknown blend and key ignored)");
    writeText(path("badoverlay.json"),
              R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf",
                  "materials":[{"zone":"Face","overlays":[{"color":"lips.png","opacity":"half"}]}]}]})");
    check(!pose::readProjectFile(path("badoverlay.json"), d, error), "a malformed overlay rejects the file");

    // Lights: absent = none (a project from before them); a kind this build does not know and an
    // unknown key are read past, every absent field is the default; a malformed one rejects the file.
    writeText(path("nolights.json"), R"({"format":"posestudio.project","version":1})");
    d = ProjectDocument();
    check(pose::readProjectFile(path("nolights.json"), d, error) && d.lights.empty(), "a project without lights has none");
    writeText(path("lights.json"),
              R"({"format":"posestudio.project","version":1,
                  "lights":[{"kind":"laser","intensity":9.0,"gobo":"leaves.png"},{"kind":"sun","tiltDeg":60.0}]})");
    d = ProjectDocument();
    check(pose::readProjectFile(path("lights.json"), d, error) && d.lights.size() == 2 &&
              d.lights[0].kind == pose::LightKind::Point && d.lights[0].intensity == 9.0f && d.lights[0].enabled &&
              d.lights[0].coneDeg == pose::SceneLight().coneDeg && d.lights[0].position == pose::SceneLight().position &&
              d.lights[1].kind == pose::LightKind::Sun && d.lights[1].tiltDeg == 60.0f &&
              d.lights[0].temperatureK == pose::kNeutralTemperatureK,
          "lights read with defaults (an unknown kind and key ignored; a light saved before the temperature is neutral)");
    writeText(path("lighttemperature.json"),
              R"({"format":"posestudio.project","version":1,"lights":[{"temperature":900},{"temperature":99000}]})");
    d = ProjectDocument();
    check(pose::readProjectFile(path("lighttemperature.json"), d, error) && d.lights.size() == 2 &&
              d.lights[0].temperatureK == pose::kTemperatureMinK && d.lights[1].temperatureK == pose::kTemperatureMaxK,
          "lights: a temperature out of range is brought inside it");
    writeText(path("badlighttemperature.json"),
              R"({"format":"posestudio.project","version":1,"lights":[{"temperature":"warm"}]})");
    check(!pose::readProjectFile(path("badlighttemperature.json"), d, error), "a light temperature that is no number rejects the file");
    writeText(path("badlight.json"),
              R"({"format":"posestudio.project","version":1,"lights":[{"kind":"spot","intensity":"bright"}]})");
    check(!pose::readProjectFile(path("badlight.json"), d, error), "a malformed light rejects the file");
    writeText(path("badlights.json"), R"({"format":"posestudio.project","version":1,"lights":{"kind":"spot"}})");
    check(!pose::readProjectFile(path("badlights.json"), d, error), "lights that are no list reject the file");
}

/// A NAME THAT IS NOT UTF-8 (a zone or a bone named by a model file in another encoding: an
/// OBJ's `newmtl M\xE9tal` in Latin-1) must not cost the project: the writer used to open —
/// and so empty — the file and then throw out of the serializer.
void checkForeignNames() {
    ProjectDocument doc;
    ProjectFigure   fig;
    fig.source = kModelSource;
    fig.pose.emplace_back("Os\xE9", glm::vec3(1.0f, 2.0f, 3.0f)); // (Latin-1: not valid UTF-8)
    pose::ProjectMaterial metal;
    metal.zone = "M\xE9tal";
    metal.params.roughness = 0.25f;
    fig.materials.push_back(metal);
    doc.figures.push_back(fig);
    bool wrote = false;
    try {
        wrote = pose::writeProjectFile(path("foreign.pss"), doc);
    } catch (...) {
        wrote = false;
    }
    ProjectDocument back;
    std::string     error;
    check(wrote && pose::readProjectFile(path("foreign.pss"), back, error) && back.figures.size() == 1 &&
              back.figures[0].materials.size() == 1 && back.figures[0].materials[0].params.roughness == 0.25f &&
              back.figures[0].materials[0].zone == "M\xEF\xBF\xBDtal" && back.figures[0].pose.size() == 1,
          "a name that is not valid UTF-8 is written with the replacement character, and the file reads");
}

/// A PROJECT FROM AN OLDER BUILD names fewer values than this build knows. The reader records
/// which keys a zone's object names; the loader puts only those over the re-imported zone's own
/// material (materialWithNamedValues), so a value the file predates stays the import's instead
/// of becoming the struct's default.
void checkNamedValues() {
    // A file the writer wrote names every value of the zone (written here: no check reads a
    // file another one made).
    ProjectDocument full;
    std::string     error;
    const bool      read = pose::writeProjectFile(path("named.pss"), makeDoc()) && pose::readProjectFile(path("named.pss"), full, error) &&
                           !full.figures.empty() && full.figures[0].materials.size() == 1;
    check(read, "a written project reads again");
    if (!read) {
        return;
    }
    const pose::ProjectMaterial& all = full.figures[0].materials[0];
    // (An imported zone as an importer might leave it: values off the struct's defaults, an eye's
    // clear shell — its transmission roughness 0, where the default is "the surface's", -1.)
    pose::MaterialParams imported;
    imported.transmissionRoughness = 0.0f;
    imported.roughness = 0.26f;
    imported.ior = 1.38f;
    imported.smoothByAngle = true;
    imported.smoothAngle = 30.0f;
    imported.uvTiling = glm::vec2(3.0f, 3.0f);
    imported.coatColor = glm::vec3(0.5f, 0.6f, 0.7f);
    imported.thinWalled = true;
    imported.maps[0].source = pose::kImportedTexture;
    const pose::MaterialParams whole = pose::materialWithNamedValues(imported, all.params, all.named);
    check(all.names("transmissionRoughness") && all.names("zone") && whole.sameValues(all.params) && whole.maps == imported.maps,
          "a zone that names every value replaces the zone's own, value for value (the maps stay the zone's)");

    // The same zone as a build before the transmission roughness, the smoothing and the UV
    // placement wrote it.
    writeText(path("older.json"),
              R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf",
                  "materials":[{"zone":"Cornea","roughness":0.4,"opacity":0.5,"baseColor":[0.1,0.2,0.3],"thinWalled":false}]}]})");
    ProjectDocument older;
    const bool      readOlder = pose::readProjectFile(path("older.json"), older, error) && older.figures.size() == 1 &&
                                older.figures[0].materials.size() == 1;
    check(readOlder && older.figures[0].materials[0].named.size() == 5 && older.figures[0].materials[0].names("roughness") &&
              !older.figures[0].materials[0].names("transmissionRoughness"),
          "the reader records the keys a zone's object names, and no others");
    // A `null` is a value the file does not have: read as absent (the default stays in `params`)
    // and NOT among the named — so the re-imported zone keeps its own value for it.
    writeText(path("nullvalue.json"),
              R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf",
                  "materials":[{"zone":"Cornea","roughness":0.4,"ior":null,"opacity":null}]}]})");
    ProjectDocument withNull;
    const bool      readNull = pose::readProjectFile(path("nullvalue.json"), withNull, error) && withNull.figures.size() == 1 &&
                               withNull.figures[0].materials.size() == 1;
    check(readNull && withNull.figures[0].materials[0].names("roughness") && !withNull.figures[0].materials[0].names("ior") &&
              !withNull.figures[0].materials[0].names("opacity") && withNull.figures[0].materials[0].named.size() == 2 &&
              pose::materialWithNamedValues(imported, withNull.figures[0].materials[0].params, withNull.figures[0].materials[0].named).ior == 1.38f,
          "a value written as null is not named: the zone keeps its own (an index of 1.38) where the default would have replaced it");
    if (!readOlder) {
        return;
    }
    const pose::ProjectMaterial& part = older.figures[0].materials[0];
    const pose::MaterialParams   merged = pose::materialWithNamedValues(imported, part.params, part.named);
    check(merged.roughness == 0.4f && merged.opacity == 0.5f && merged.baseColor == glm::vec3(0.1f, 0.2f, 0.3f) && !merged.thinWalled,
          "the values the file names are the file's");
    check(merged.transmissionRoughness == 0.0f && merged.ior == 1.38f && merged.smoothByAngle && merged.smoothAngle == 30.0f &&
              merged.uvTiling == glm::vec2(3.0f, 3.0f) && merged.coatColor == glm::vec3(0.5f, 0.6f, 0.7f) &&
              part.params.transmissionRoughness == -1.0f, // (… which is what the file's own values hold for it: the default)
          "the values it does not name stay the zone's own, not the struct's defaults (an eye shell's transmission roughness)");
}

/// A file edited by hand: a number no float holds rejects it whole (1e39 is a finite double
/// and an infinite float); a number outside the range its value can take is held to the range,
/// and one inside — a zero, a default, an importer's value past the tab's own row — is kept.
void checkValueRanges() {
    ProjectDocument d;
    std::string     error;
    const auto      rejected = [&](const char* name, const char* body) {
        writeText(path(name), std::string(R"({"format":"posestudio.project","version":1,)") + body + "}");
        return !pose::readProjectFile(path(name), d, error);
    };
    check(rejected("huge1.json", R"("figures":[{"source":"/x.duf","materials":[{"zone":"Torso","roughness":1e39}]}])") &&
              rejected("huge2.json", R"("figures":[{"source":"/x.duf","materials":[{"zone":"Torso","uvTiling":[1,1e39]}]}])") &&
              rejected("huge3.json", R"("figures":[{"source":"/x.duf","materials":[{"zone":"Torso","overlays":[{"opacity":-1e39}]}]}])"),
          "a material or overlay value past a float's range rejects the file");
    check(rejected("huge4.json", R"("environment":{"settings":{"exposure":1e39}})") &&
              rejected("huge5.json", R"("environment":{"settings":{"backdropMode":1e30}})") &&
              rejected("huge6.json", R"("camera":{"distance":1e39})") && rejected("huge7.json", R"("lights":[{"intensity":1e39}])"),
          "a lighting dial, a camera value or a light value past its type's range rejects the file");

    writeText(path("ranges.json"),
              R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf","materials":[{"zone":"Torso",
                  "ior":-1,"displacementStrength":1e30,"opacity":3,"metalness":-0.5,"thinFilmIor":40,"smoothAngle":720,
                  "detailTiles":0,"detailTilesV":0,"normalStrength":8,"bumpStrength":-2,"transmissionRoughness":-1,
                  "uvTiling":[-1,2],"emission":50,"specular":2.5,"baseColor":[-1,0.5,2],
                  "overlays":[{"offsetX":1e30,"offsetY":-0.25,"rotation":-1e30,"scale":0,"gamma":100,"bumpStrength":-9,"tint":[2,0.5,-1]}]}]}]})");
    d = ProjectDocument();
    const bool read = pose::readProjectFile(path("ranges.json"), d, error) && d.figures.size() == 1 && d.figures[0].materials.size() == 1 &&
                      d.figures[0].materials[0].params.overlays.size() == 1;
    check(read, "a file with values outside their ranges reads");
    if (read) {
        const pose::MaterialParams& p = d.figures[0].materials[0].params;
        check(p.ior == 1.0f && p.displacementStrength == 100.0f && p.opacity == 1.0f && p.metalness == 0.0f && p.thinFilmIor == 3.0f &&
                  p.smoothAngle == 180.0f && vec3Equal(p.baseColor, glm::vec3(0.0f, 0.5f, 2.0f)),
              "... each held to the range its value can take");
        check(p.detailTiles == 0.0f && p.detailTilesV == 0.0f && p.normalStrength == 8.0f && p.bumpStrength == -2.0f &&
                  p.transmissionRoughness == -1.0f && p.uvTiling == glm::vec2(-1.0f, 2.0f) && p.emission == 50.0f && p.specular == 2.5f,
              "... and what the tab's rows do not reach but a default or an importer holds is kept as it is");
        const pose::MaterialOverlay& o = p.overlays[0];
        check(o.offset == glm::vec2(1.0f, -0.25f) && o.rotation == -180.0f && o.scale == pose::kOverlayScaleMin && o.gamma == 5.0f &&
                  o.bumpStrength == -4.0f && vec3Equal(o.tint, glm::vec3(1.0f, 0.5f, 0.0f)),
              "... an overlay's controls to their fields' ranges");
    }
}

/// THE POSE FILE (posefile.h): one row a line, a row its line's last three parts as numbers and
/// everything before them as its name.
void checkPoseFile() {
    // A round trip: a rotation row, a name with blanks in it (a rig in another naming convention),
    // the snapshot's @trans: and @pin: rows, and values that need all nine digits to come back.
    pose::PoseRows rows;
    rows.emplace_back("lShin", glm::vec3(60.0f, 0.0f, -0.0f));
    rows.emplace_back("Bip001 L UpperArm", glm::vec3(0.1f, -33.3333321f, 179.999985f));
    rows.emplace_back("@trans:hip", glm::vec3(0.0123456789f, -0.31f, 1.0e-7f));
    rows.emplace_back("@pin:lHand", glm::vec3(1.0f, 0.0f, 0.0f));
    rows.emplace_back("@join:lHand|Bip001 R Hand", glm::vec3(1.0f, 0.0f, 0.0f)); // (a joined pin: two names in one row)
    rows.emplace_back("@join2:lHand|Bip001 R Hand|Bip001 R Forearm", glm::vec3(0.0123456789f, -0.0456f, 1.0e-4f)); // (its moved pin point: three names, an offset)
    rows.emplace_back("neck", glm::vec3(-359.999969f, 12.3456783f, 1.17549435e-38f));
    pose::PoseRows back;
    check(pose::writePoseFile(path("roundtrip.pose"), rows) && pose::readPoseFile(path("roundtrip.pose"), back) && sameRows(rows, back),
          "pose file: a round trip comes back bit for bit (a name with blanks, @trans:, @pin: and @join: rows, nine digits)");

    // What the format cannot hold is left out by the writer: a row with no name, one of blanks
    // alone, one with a line break in it.
    pose::PoseRows odd = {{"", glm::vec3(1.0f)}, {"  \t", glm::vec3(2.0f)}, {"two\nlines", glm::vec3(3.0f)}, {"hip", glm::vec3(4.0f, 5.0f, 6.0f)}};
    check(pose::writePoseFile(path("odd.pose"), odd) && pose::readPoseFile(path("odd.pose"), back) && back.size() == 1 && back[0].first == "hip" &&
              back[0].second == glm::vec3(4.0f, 5.0f, 6.0f),
          "pose file: a row whose name the format cannot hold is left out, the rest written");

    // The reader's line rules.
    const auto reads = [&](const char* name, const std::string& text, pose::PoseRows& out) {
        writeText(path(name), text);
        return pose::readPoseFile(path(name), out);
    };
    check(reads("crlf.pose", "lShin 60 0 0\r\n\r\n   \r\n@pin:lHand 1 0 0\r\n", back) && back.size() == 2 && back[0].first == "lShin" &&
              back[1].first == "@pin:lHand" && back[0].second == glm::vec3(60.0f, 0.0f, 0.0f),
          "pose file: Windows line ends and blank lines are read past");
    check(reads("ends.pose", "  \tlShin \t 10   20\t30  \n", back) && back.size() == 1 && back[0].first == "lShin" &&
              back[0].second == glm::vec3(10.0f, 20.0f, 30.0f),
          "pose file: blanks at a line's two ends and between its parts are not the name's");
    check(reads("nonewline.pose", "lShin 1 2 3\nrShin 4 5 6", back) && back.size() == 2 && back[1].second == glm::vec3(4.0f, 5.0f, 6.0f),
          "pose file: a last line without a line end is a row");
    check(reads("wrap.pose", "lShin 400 -725 360\n@trans:hip 400 -725 360\n", back) && back.size() == 2 &&
              back[0].second == glm::vec3(40.0f, -5.0f, 0.0f) && back[1].second == glm::vec3(400.0f, -725.0f, 360.0f),
          "pose file: a rotation is wrapped by whole turns, an @-row's numbers are kept as written");
    check(reads("empty.pose", "", back) && back.empty(), "pose file: an empty file is an empty pose");

    // The rejections: every line that is not blank must be a name and three numbers.
    back = rows;
    check(!reads("cut.pose", "lShin 60 0 0\nrShin 60 0", back) && back.empty(),
          "pose file: a last row cut short rejects the file, and no row of it is handed over");
    check(!reads("noname.pose", "lShin 60 0 0\n 1 2 3\n", back), "pose file: three numbers and no name reject the file");
    check(!reads("nan.pose", "lShin nan 0 0\n", back) && !reads("inf.pose", "lShin 0 inf 0\n", back),
          "pose file: a value that is no finite number rejects the file");
    check(!reads("huge.pose", "lShin 1e39 0 0\n", back), "pose file: a number past a float's range rejects the file");
    check(!reads("word.pose", "lShin 60 abc 0\n", back) && !reads("junk.pose", "lShin 60 12abc 0\n", back),
          "pose file: a part that is no number, or a number with something after it, rejects the file");
    check(!pose::readPoseFile(path("nosuchfile.pose"), back) && back.empty(), "pose file: a missing file is no pose");
}

/// EVERY VALUE OF A MATERIAL, THROUGH A PROJECT. The material codec is walked value by value in
/// material-file-check; this is the project's half: the same every-value material as ONE ZONE of
/// a figure, through writeProjectFile / readProjectFile, asked back value by value through the
/// material's own tables — and through ProjectMaterial::named, which is what decides, per value,
/// whether a re-imported zone gets the file's value or keeps its own (materialWithNamedValues). A
/// value forgotten on the way in or out reads back as its default, and a key the reader does not
/// record as named is a value an opened project silently drops.
void checkEveryMaterialValue() {
    using namespace pose;
    const MaterialParams fresh;
    ProjectMaterial      zone;
    zone.zone = "Every Value";
    zone.params = checkmaterial::everyValueSet();
    zone.textures = checkmaterial::everySlotMapped();
    ProjectFigure figure;
    figure.source = kFigureSource;
    figure.materials.push_back(zone);
    ProjectDocument doc;
    doc.figures.push_back(figure);

    ProjectDocument back;
    std::string     error;
    const bool      read = writeProjectFile(path("everyvalue.pss"), doc) && readProjectFile(path("everyvalue.pss"), back, error) &&
                           back.figures.size() == 1 && back.figures[0].materials.size() == 1;
    check(read, "every value: a project whose zone has every value of a material set is written and read");
    if (!read) {
        return;
    }
    const ProjectMaterial& got = back.figures[0].materials[0];
    check(checkmaterial::sameAsWritten(zone.params, got.params, true) && got.params.sameValues(zone.params) && got.zone == zone.zone,
          "every value: each field, color, layer switch and tableless value comes back as written (the object's smoothing with them)");
    check(checkmaterial::sameTextures(zone.textures, got.textures) && static_cast<int>(got.textures.size()) == kMaterialMapCount,
          "every value: every slot's map comes back, channel and inversion marks and all");

    // NAMED: every key the codec writes for the zone is recorded as named by the reader ...
    const nlohmann::json written = materialToJson(zone.params, zone.textures);
    bool                 everyKeyNamed = !written.empty();
    for (auto it = written.begin(); it != written.end(); ++it) {
        if (!got.names(it.key().c_str())) {
            checktool::note("the key \"%s\" is written and not recorded as named", it.key().c_str());
            everyKeyNamed = false;
        }
    }
    check(everyKeyNamed && got.names("zone") && got.named.size() == written.size() + 1,
          "every value: the reader records every key of the zone's object as named, and no other");
    // ... so the zone, laid over ANOTHER material by its named values, is the zone as saved.
    MaterialParams imported;
    imported.roughness = 0.91f;
    imported.transmissionRoughness = 0.05f;
    imported.smoothByAngle = !zone.params.smoothByAngle;
    const MaterialParams whole = materialWithNamedValues(imported, got.params, got.named);
    check(checkmaterial::sameAsWritten(zone.params, whole, true) && whole.sameValues(zone.params),
          "every value: laid over a re-imported zone by the names the file gave, the zone is the zone as saved");

    // EACH VALUE ON ITS OWN: a project whose zone names ONE key changes that value of a zone and
    // no other — for every key the codec writes. (One file: a zone for each key.)
    nlohmann::json zones = nlohmann::json::array();
    std::vector<std::string> keys;
    for (auto it = written.begin(); it != written.end(); ++it) {
        if (it.key() == "textures" || it.key() == "overlays") {
            continue; // (not values: a zone's maps and overlays are applied apart)
        }
        nlohmann::json one = nlohmann::json::object();
        one["zone"] = it.key();
        one[it.key()] = it.value();
        zones.push_back(one);
        keys.push_back(it.key());
    }
    const nlohmann::json file = {{"format", "posestudio.project"},
                                 {"version", 1},
                                 {"figures", nlohmann::json::array({{{"source", "/x.duf"}, {"materials", zones}}})}};
    writeText(path("onevalue.json"), file.dump(1));
    ProjectDocument each;
    const bool      readEach = readProjectFile(path("onevalue.json"), each, error) && each.figures.size() == 1 &&
                               each.figures[0].materials.size() == keys.size() && !keys.empty();
    bool eachAlone = readEach;
    for (std::size_t i = 0; readEach && i < keys.size(); ++i) {
        const ProjectMaterial& one = each.figures[0].materials[i];
        const MaterialParams   over = materialWithNamedValues(fresh, one.params, one.named);
        const bool named = one.named.size() == 2 && one.names("zone") && one.names(keys[i].c_str());
        // The one value is the zone's (the same as naming that key alone from the whole material),
        // it is a change at all, and over the whole material it changes nothing.
        const bool right = over.sameValues(materialWithNamedValues(fresh, zone.params, {keys[i]})) && !over.sameValues(fresh) &&
                           materialWithNamedValues(zone.params, one.params, one.named).sameValues(zone.params);
        if (!named || !right) {
            checktool::note("the key \"%s\" alone: %s", keys[i].c_str(), !named ? "not recorded as the one named value" : "not the one value changed");
            eachAlone = false;
        }
    }
    check(eachAlone, "every value: a zone that names one key changes that one value of a zone, for every key there is");
}

/// EVERY CARTOON STYLE, AND THE GREY PICTURE. The checks above read two styles back; the Style
/// picker shows a scene's style by finding the settings among ALL of them (toonPresetOf), so two
/// styles that came out equal, or one a range of the table cuts, would read as *Custom* — or as
/// another style — after a save.
void checkCartoonStyles() {
    bool itself = true;
    bool inRange = true;
    bool survives = true;
    for (int i = 0; i < pose::kToonPresetCount; ++i) {
        const pose::ToonSettings style = pose::toonPreset(i);
        if (pose::toonPresetOf(style) != i) {
            checktool::note("style %d (%s) is found as style %d", i, pose::kToonPresetNames[i], pose::toonPresetOf(style));
            itself = false;
        }
        if (pose::clampedToonSettings(style) != style) {
            checktool::note("style %d (%s) has a value outside its range", i, pose::kToonPresetNames[i]);
            inRange = false;
        }
        ProjectDocument doc;
        doc.toon = style;
        ProjectDocument back;
        std::string     error;
        if (!(pose::writeProjectFile(path("style.pss"), doc) && pose::readProjectFile(path("style.pss"), back, error) && back.toon == style &&
              pose::toonPresetOf(back.toon) == i)) {
            checktool::note("style %d (%s) does not come back from a file as itself", i, pose::kToonPresetNames[i]);
            survives = false;
        }
    }
    check(itself, "cartoon styles: every style is found as itself, and as no other");
    check(inRange, "... every one lies inside the ranges the settings are kept in");
    check(survives, "... and every one comes back from a project file as that style");

    // Saturation 0 is a GREY PICTURE: the ink and the paper lose their color with the surfaces
    // (a blue ink over grey surfaces is no greyscale drawing); from 100 % up they are as chosen.
    pose::ToonSettings colored;
    colored.lineColor = glm::vec3(0.05f, 0.10f, 0.60f);
    colored.paper = glm::vec3(0.90f, 0.80f, 0.50f);
    colored.saturation = 0.0f;
    const glm::vec3 ink = pose::toonInk(colored);
    const glm::vec3 paper = pose::toonPaper(colored);
    const auto      grey = [](const glm::vec3& c) { return std::abs(c.r - c.g) < 1.0e-5f && std::abs(c.g - c.b) < 1.0e-5f; };
    colored.saturation = 0.5f;
    const glm::vec3 half = pose::toonInk(colored);
    const auto      chosen = [](const pose::ToonSettings& t) {
        return glm::length(pose::toonInk(t) - t.lineColor) < 1.0e-6f && glm::length(pose::toonPaper(t) - t.paper) < 1.0e-6f;
    };
    colored.saturation = 1.0f;
    const bool atFull = chosen(colored);
    colored.saturation = 1.6f;
    check(grey(ink) && grey(paper) && paper.r > ink.r + 0.3f && !grey(half) && half.b - half.r < colored.lineColor.b - colored.lineColor.r && atFull &&
              chosen(colored),
          "cartoon: at Saturation 0 the ink and the paper are grey, half way between at 50, and as chosen from 100 up");
}

/// What the tool says of itself: for --help, and for an argument it does not know.
// THE SCENE PANEL's outline (sceneoutline.h): the collections, and for every figure, object,
// fitted piece, light and camera its name, the collection it is filed in, its place there and
// its two visibility switches.
void checkOutline() {
    std::string error;

    ProjectDocument in = makeDoc();
    // Three collections, side by side: the first (renamed), "Props" (left out of renders) and
    // "Lamps" (hidden in the viewport, listed before Props).
    in.collections = pose::defaultCollections();
    in.collections[0].name = "My Scene";
    {
        pose::OutlineCollection props;
        props.id = 3;
        props.name = "Props";
        props.order = 2;
        props.hiddenRender = true;
        props.unselectable = true;
        pose::OutlineCollection lamps;
        lamps.id = 5;
        lamps.name = "Lamps \"warm\"";
        lamps.order = 1;
        lamps.hiddenViewport = true;
        in.collections.push_back(props);
        in.collections.push_back(lamps);
    }
    // A figure named, moved into Props and left out of renders; her hair renamed and hidden.
    in.figures[0].name = "Hero";
    in.figures[0].outline.collection = 3;
    in.figures[0].outline.order = 4;
    in.figures[0].outline.hiddenRender = true;
    in.figures[0].outline.unselectable = true;
    in.figures[0].outlined = true;
    in.figures[0].attachments[0].name = "Her Hair";
    in.figures[0].attachments[0].outline.hiddenViewport = true;
    in.figures[0].attachments[0].outlined = true;
    // A light and a camera filed in Lamps, the light hidden in the viewport.
    in.lights[0].outline.collection = 5;
    in.lights[0].outline.order = 7;
    in.lights[0].outline.hiddenViewport = true;
    pose::SceneCamera camera;
    camera.name = "Camera 1";
    camera.outline.collection = 5;
    camera.outline.order = 8;
    camera.outline.hiddenViewport = true;
    camera.outline.unselectable = true;
    in.cameras = {camera};

    ProjectDocument out;
    const bool      written = pose::writeProjectFile(path("outline.pss"), in);
    const bool      read = written && pose::readProjectFile(path("outline.pss"), out, error);
    check(read && out.collections == in.collections,
          "outline: the collections come back — ids, names (one with quotes in it), order, both switches");
    check(read && out.figures.size() == in.figures.size() && out.figures[0].name == "Hero" && out.figures[0].outlined &&
              out.figures[0].outline == in.figures[0].outline,
          "outline: a figure's name, its collection, its place and its switches come back");
    check(read && out.figures[0].attachments.size() == 2 && out.figures[0].attachments[0].name == "Her Hair" &&
              out.figures[0].attachments[0].outlined && out.figures[0].attachments[0].outline.hiddenViewport &&
              !out.figures[0].attachments[1].outlined && out.figures[0].attachments[1].name.empty(),
          "outline: a fitted piece's name and switches come back; a piece that has none says none");
    check(read && out.figures.size() >= 2 && !out.figures[1].outlined && out.figures[1].name.empty(),
          "outline: a figure the document says nothing of comes back saying nothing (the scene then files it)");
    check(read && !out.lights.empty() && out.lights[0].outline == in.lights[0].outline && out.lights[1].outline == pose::OutlineSlot(),
          "outline: a light's collection, place and switches come back; an untouched light's are the defaults");
    check(read && out.cameras.size() == 1 && out.cameras[0].outline == camera.outline,
          "outline: a camera's collection, place and viewport switch come back");
    const std::string text = written ? fileBytes(path("outline.pss")) : std::string();
    check(text.find("\"collections\"") != std::string::npos && text.find("\"outline\"") != std::string::npos &&
              text.find("\"hiddenViewport\"") != std::string::npos && text.find("\"hiddenRender\"") != std::string::npos,
          "outline: the file names the collections, and each entry's outline, by their keys");
    check(read && out.collections.size() == 3 && out.collections[1].unselectable && !out.collections[2].unselectable &&
              out.figures[0].outline.unselectable && !out.lights[0].outline.unselectable && out.cameras[0].outline.unselectable &&
              text.find("\"unselectable\"") != std::string::npos,
          "outline: the third switch (not selectable by a click) comes back for a collection, a figure and a camera");

    // A document with no collections writes none, and reads back with none.
    {
        ProjectDocument plain = makeDoc();
        ProjectDocument plainOut = in;
        const bool      ok = pose::writeProjectFile(path("outlineplain.pss"), plain) && pose::readProjectFile(path("outlineplain.pss"), plainOut, error);
        check(ok && fileBytes(path("outlineplain.pss")).find("\"collections\"") == std::string::npos && plainOut.collections.empty(),
              "outline: a document with no collections writes none and reads back with none");
    }

    // A project from before the Scene panel: no collections, nothing outlined, every light and
    // camera at the default place — whatever the document read into held.
    writeText(path("nooutline.json"),
              R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf","attachments":[{"source":"/hair.duf"}]}],)"
              R"("lights":[{"kind":"spot"}],"cameras":[{"name":"Camera 1"}]})");
    ProjectDocument old = in;
    const bool      oldRead = pose::readProjectFile(path("nooutline.json"), old, error);
    check(oldRead && old.collections.empty() && old.figures.size() == 1 && !old.figures[0].outlined && old.figures[0].name.empty() &&
              old.figures[0].attachments.size() == 1 && !old.figures[0].attachments[0].outlined,
          "outline: an older project names no collection, and its figures and fitted pieces nothing of the outline");
    check(oldRead && old.lights.size() == 1 && old.lights[0].outline == pose::OutlineSlot() && old.cameras.size() == 1 &&
              old.cameras[0].outline == pose::OutlineSlot(),
          "outline: ... and its lights and cameras are in the first collection, shown, and in renders");

    // A list of collections that is not sound is MADE sound: the first one given, a repeated id
    // dropped. And a file of the one day collections nested (a "parent" key) reads flat: the key
    // is passed over, every collection stands beside the others.
    writeText(path("unsound.json"),
              R"({"format":"posestudio.project","version":1,"figures":[],"collections":[)"
              R"({"id":2,"name":"A","parent":9},{"id":2,"name":"again","parent":0},)"
              R"({"id":4,"name":"B","parent":6},{"id":6,"name":"C","parent":4},{"name":"no id"}]})");
    ProjectDocument unsound;
    const bool      unsoundRead = pose::readProjectFile(path("unsound.json"), unsound, error);
    check(unsoundRead && unsound.collections.size() == 4 && pose::findCollection(unsound.collections, pose::kRootCollection) != nullptr &&
              pose::findCollection(unsound.collections, 2) != nullptr && pose::findCollection(unsound.collections, 2)->name == "A" &&
              pose::findCollection(unsound.collections, 4) != nullptr && pose::findCollection(unsound.collections, 6) != nullptr,
          "outline: an unsound list is made sound (a first collection, no id twice), and a nested file's collections read side by side");
    check(written && text.find("\"parent\"") == std::string::npos,
          "outline: no collection is written as inside another (collections are flat)");

    // An unknown key is read past; a missing value is the default.
    writeText(path("outlinekeys.json"),
              R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf","name":"N","outline":{"collection":1,"future":true}}],)"
              R"("collections":[{"id":0,"name":"R","parent":-1},{"id":1,"name":"One","parent":0,"color":"red"}]})");
    ProjectDocument keys;
    check(pose::readProjectFile(path("outlinekeys.json"), keys, error) && keys.figures.size() == 1 && keys.figures[0].outlined &&
              keys.figures[0].outline.collection == 1 && keys.figures[0].outline.order == 0 && !keys.figures[0].outline.hiddenViewport &&
              keys.collections.size() == 2 && keys.collections[1].name == "One",
          "outline: a key a later version adds is read past, and a value not named is the default");

    // Malformed entries reject the file, saying where.
    struct Bad {
        const char* json;
        const char* says;
    };
    const Bad bad[] = {
        {R"("collections":{"id":1})", "collections"},
        {R"("collections":[{"id":"one"}])", "collection entry"},
        {R"("collections":[{"id":1,"name":7}])", "name"},
        {R"("collections":[{"id":1,"name":"P","hiddenRender":"yes"}])", "hiddenRender"},
        {R"("figures":[{"source":"/x.duf","outline":3}])", "outline"},
        {R"("figures":[{"source":"/x.duf","outline":{"collection":"root"}}])", "collection"},
        {R"("figures":[{"source":"/x.duf","name":12}])", "name"},
        {R"("figures":[],"lights":[{"kind":"spot","outline":{"hiddenViewport":3}}])", "hiddenViewport"},
        {R"("figures":[],"cameras":[{"name":"C","outline":[]}])", "outline"},
        {R"("figures":[{"source":"/x.duf","outline":{"unselectable":"no"}}])", "unselectable"},
        {R"("collections":[{"id":1,"name":"P","unselectable":1}])", "unselectable"},
    };
    int refused = 0;
    int said = 0;
    for (const Bad& b : bad) {
        const std::string body = std::string(R"({"format":"posestudio.project","version":1,)") +
                                 (std::string(b.json).find("\"figures\"") == std::string::npos ? R"("figures":[],)" : "") + b.json + "}";
        writeText(path("outlinebad.json"), body);
        ProjectDocument d;
        std::string     why;
        if (!pose::readProjectFile(path("outlinebad.json"), d, why)) {
            ++refused;
            said += why.find(b.says) != std::string::npos ? 1 : 0;
        }
    }
    const int cases = static_cast<int>(sizeof(bad) / sizeof(bad[0]));
    check(refused == cases, "outline: a malformed collection, name or outline rejects the file (eleven ways)");
    check(said == cases, "outline: ... and the error names what was wrong");
}

const char* const kUsage =
    "usage: PoseStudioProjectFileCheck                  the checks of the .pss project codec and the .pose file codec\n"
    "                                                   (CTest project-file-check)\n"
    "       PoseStudioProjectFileCheck --keep <folder>  ... and every file they write is left in <folder>\n";

/// THE VIEW (ProjectView): the shade mode the scene was saved in, stored BY THE NAME of its
/// picker row — a row's index is not stable (rows have been inserted), its name is.
void checkView() {
    // The names are what a file holds: each row has one, no two rows share one, and a name
    // finds its row again (whatever the case it is typed in).
    bool everyRowNamed = pose::kShadeModeCount > 0;
    for (int row = 0; row < pose::kShadeModeCount; ++row) {
        const std::string name = pose::projectShadeModeName(row);
        everyRowNamed = everyRowNamed && !name.empty() && pose::projectShadeModeRow(name) == row;
    }
    check(everyRowNamed, "view: every row of the shading picker has a name of its own that finds it again");
    check(pose::projectShadeModeName(-1).empty() && pose::projectShadeModeName(pose::kShadeModeCount).empty(),
          "view: a row there is none of has no name");
    const int cartoon = pose::projectShadeModeRow("Cartoon Shaded");
    check(cartoon >= 0 && pose::projectShadeModeRow("cartoon shaded") == cartoon && pose::projectShadeModeRow("CARTOON SHADED") == cartoon,
          "view: a name is the same name in any case");
    check(pose::projectShadeModeRow("") == -1 && pose::projectShadeModeRow("Cartoon") == -1 && pose::projectShadeModeRow("Cartoon Shaded 2") == -1 &&
              pose::projectShadeModeRow("Hologram") == -1,
          "view: no name, part of a name, a name with more after it and an unknown name are no row");

    // A round trip, for every row: written by name, read back as that name, finding that row.
    bool        everyRowComesBack = pose::kShadeModeCount > 0;
    std::string error;
    for (int row = 0; row < pose::kShadeModeCount; ++row) {
        ProjectDocument in = makeDoc();
        in.view.shadeMode = pose::projectShadeModeName(row);
        ProjectDocument out;
        everyRowComesBack = everyRowComesBack && pose::writeProjectFile(path("view.pss"), in) &&
                            pose::readProjectFile(path("view.pss"), out, error) && out.view.shadeMode == in.view.shadeMode &&
                            pose::projectShadeModeRow(out.view.shadeMode) == row && out.figures.size() == in.figures.size() &&
                            out.lights == in.lights;
    }
    check(everyRowComesBack, "view: the shade mode comes back, for every row of the picker (and the rest of the document with it)");

    // What the file holds is the NAME, under `view` — never the row's number.
    ProjectDocument named = makeDoc();
    named.view.shadeMode = "Cartoon Shaded";
    check(pose::writeProjectFile(path("named.pss"), named), "view: a document that names a shade mode is written");
    const std::string text = fileBytes(path("named.pss"));
    check(text.find("\"view\"") != std::string::npos && text.find("\"shadeMode\": \"Cartoon Shaded\"") != std::string::npos,
          "view: the file holds the mode's name, under \"view\"");
    check(text.find("\"version\": 1") != std::string::npos, "view: ... and is still a version 1 document (an older build reads past the key)");

    // No mode named: nothing is written, and that is what a file from before the key reads as —
    // "", which whoever opens the document takes as "the default mode" (as every project opened
    // before the key).
    const ProjectDocument silent = makeDoc();
    check(silent.view.shadeMode.empty() && pose::writeProjectFile(path("silent.pss"), silent) &&
              fileBytes(path("silent.pss")).find("\"view\"") == std::string::npos,
          "view: a document that names no shade mode writes no \"view\"");
    ProjectDocument d = named; // (holds a mode: the read must take it away)
    check(pose::readProjectFile(path("silent.pss"), d, error) && d.view.shadeMode.empty(),
          "view: a file without it names no shade mode (the scene then opens in the default one)");
    writeText(path("oldproject.json"),
              R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf"}],
                  "camera":{"target":[0,1,0],"yaw":0.1,"pitch":0.2,"distance":3.0}})");
    d = named;
    check(pose::readProjectFile(path("oldproject.json"), d, error) && d.view.shadeMode.empty() && d.figures.size() == 1,
          "view: a project from before the key reads as one that names none");

    // A LATER VERSION's file: a mode this build has no row for is no error — the name is kept as
    // written and finds no row (the opener then shows the default mode, and says so) — and a key
    // of the view this build does not know is read past.
    writeText(path("futureview.json"),
              R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf"}],
                  "view":{"shadeMode":"Hologram","skeleton":true,"panels":{"left":1}}})");
    d = ProjectDocument();
    check(pose::readProjectFile(path("futureview.json"), d, error) && d.view.shadeMode == "Hologram" &&
              pose::projectShadeModeRow(d.view.shadeMode) == -1 && d.figures.size() == 1,
          "view: an unknown shade mode's name does not reject the file, and is no row of this build");
    writeText(path("emptyview.json"), R"({"format":"posestudio.project","version":1,"view":{}})");
    d = named;
    check(pose::readProjectFile(path("emptyview.json"), d, error) && d.view.shadeMode.empty(), "view: a view that says nothing names no shade mode");

    // Malformed: a mode that is no name, or a view that is no object, rejects the WHOLE file —
    // and the error says which value it was.
    const auto rejected = [&](const char* name, const char* viewJson, const char* mustSay) {
        writeText(path(name), std::string(R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf"}],"view":)") + viewJson + "}");
        ProjectDocument bad = named;
        std::string     why;
        const bool      read = pose::readProjectFile(path(name), bad, why);
        return !read && bad.figures.empty() && bad.view.shadeMode.empty() && why.find("view") != std::string::npos &&
               why.find(mustSay) != std::string::npos;
    };
    check(rejected("viewnumber.json", R"({"shadeMode":4})", "shadeMode"), "view: a shade mode given as a row's number rejects the file (rows move: a name is asked for)");
    check(rejected("viewnull.json", R"({"shadeMode":null})", "shadeMode") && rejected("viewlist.json", R"({"shadeMode":["Cartoon Shaded"]})", "shadeMode"),
          "view: a shade mode that is no text rejects the file");
    check(rejected("viewtext.json", R"("Cartoon Shaded")", "not an object") && rejected("viewarray.json", R"([])", "not an object"),
          "view: a view that is no object rejects the file");
}

/// THE SCENE CAMERAS AND THE VIEWS (scene/scenecamera.h; ProjectDocument::cameras / ::views): a
/// project carries every camera with all of its settings, which view the viewport showed, and
/// where each of the seven built-in views stood — and a project from before them opens as it
/// always did.
void checkCameras() {
    std::string error;

    // A camera's every field, a default one, and the views: there and back.
    ProjectDocument in = makeDoc();
    pose::SceneCamera portrait;
    portrait.name = "Portrait, 85 mm";
    portrait.position = glm::vec3(-0.75f, 1.5f, 3.25f);
    portrait.turnDeg = -12.5f;
    portrait.tiltDeg = 4.25f;
    portrait.rollDeg = 90.0f;
    portrait.focalLengthMm = 85.0f;
    portrait.sensorWidthMm = 23.6f;
    portrait.shiftX = -0.125f;
    portrait.shiftY = 0.25f;
    portrait.clipNear = 0.125f;
    portrait.clipFar = 250.0f;
    portrait.depthOfField = true;
    portrait.fStop = 1.4f;
    portrait.focusDistance = 3.5f;
    portrait.blades = 7;
    portrait.bladeRotationDeg = 15.0f;
    portrait.anamorphic = 1.5f;
    portrait.exposureMode = pose::CameraExposure::Manual;
    portrait.projection = pose::CameraProjection::Fisheye;
    portrait.bladeCurvature = 0.75f;
    portrait.temperatureK = 3200.0f;
    portrait.tint = -0.25f;
    portrait.shutterSpeed = 250.0f;
    portrait.iso = 400.0f;
    portrait.exposureCompensation = -0.5f;
    portrait.headlampMode = pose::HeadlampMode::On;
    portrait.headlampTemperatureK = 3200.0f;
    portrait.headlampColor = glm::vec3(1.0f, 0.5f, 0.25f);
    portrait.headlampIntensity = 2.5f;
    portrait.headlampSpecular = 0.25f;
    portrait.headlampShadow = 0.5f;
    portrait.headlampCel = true;
    portrait.keepAimed = true;
    portrait.aimModel = 2;
    portrait.aimJoint = "lHand";
    portrait.aimPoint = glm::vec3(0.5f, 1.25f, -0.25f);
    pose::SceneCamera plain;
    plain.name = "Camera 2";
    in.cameras = {portrait, plain};
    in.views.present = true;
    in.views.current = "camera";
    in.views.camera = 1;
    for (int slot = 0; slot < pose::kProjectViewCount; ++slot) {
        pose::ProjectViewFraming& f = in.views.framings[static_cast<std::size_t>(slot)];
        f.present = true;
        f.target = glm::vec3(0.25f * static_cast<float>(slot), 1.0f, -0.5f);
        f.yaw = 0.125f * static_cast<float>(slot);
        f.pitch = 0.0625f * static_cast<float>(slot);
        f.distance = 2.0f + static_cast<float>(slot);
        f.roll = -0.25f * static_cast<float>(slot);
    }
    ProjectDocument out;
    const bool      written = pose::writeProjectFile(path("cameras.pss"), in);
    const bool      read = written && pose::readProjectFile(path("cameras.pss"), out, error);
    check(read && out.cameras.size() == 2 && out.cameras[0] == portrait && out.cameras[1] == plain,
          "cameras: every setting of a camera comes back (placement, Keep Aimed and its target, lens, projection, depth of field, exposure, white balance, headlamp), and a default one, in order");
    bool framingsBack = read && out.views.present && out.views.current == "camera" && out.views.camera == 1;
    for (int slot = 0; framingsBack && slot < pose::kProjectViewCount; ++slot) {
        const pose::ProjectViewFraming& a = in.views.framings[static_cast<std::size_t>(slot)];
        const pose::ProjectViewFraming& b = out.views.framings[static_cast<std::size_t>(slot)];
        framingsBack = b.present && vec3Equal(a.target, b.target) && a.yaw == b.yaw && a.pitch == b.pitch &&
                       a.distance == b.distance && a.roll == b.roll;
    }
    check(framingsBack, "views: the view shown, the camera looked through and where each of the seven views stood come back");
    check(read && out.figures.size() == in.figures.size() && out.lights == in.lights,
          "cameras: ... and the rest of the document with them");
    const std::string text = written ? fileBytes(path("cameras.pss")) : std::string();
    check(text.find("\"cameras\"") != std::string::npos && text.find("\"views\"") != std::string::npos &&
              text.find("\"focalLengthMm\"") != std::string::npos && text.find("\"perspective\"") != std::string::npos &&
              text.find("\"version\": 1") != std::string::npos,
          "cameras: the file names them under \"cameras\" and \"views\", and is still a version 1 document");

    // A scene with no camera writes no list, and a project from before cameras reads as one
    // with none and no remembered views (the opener then takes its `camera` as it always did).
    const ProjectDocument bare = makeDoc();
    check(bare.cameras.empty() && !bare.views.present && pose::writeProjectFile(path("nocameras.pss"), bare) &&
              fileBytes(path("nocameras.pss")).find("\"cameras\"") == std::string::npos &&
              fileBytes(path("nocameras.pss")).find("\"views\"") == std::string::npos,
          "cameras: a document with none writes neither key");
    ProjectDocument d = in;
    check(pose::readProjectFile(path("nocameras.pss"), d, error) && d.cameras.empty() && !d.views.present,
          "cameras: a file without them has no camera and no remembered views");
    writeText(path("oldcamera.json"),
              R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf"}],
                  "camera":{"target":[0,1,0],"yaw":0.5,"pitch":0.25,"distance":3.0,"ortho":true}})");
    d = in;
    check(pose::readProjectFile(path("oldcamera.json"), d, error) && d.cameras.empty() && !d.views.present &&
              d.camera.yaw == 0.5f && d.camera.distance == 3.0f && d.camera.ortho,
          "cameras: a project from before them keeps its one framing, as it was read before");

    // Defaults, numbers brought inside their limits, and keys of a later version read past.
    writeText(path("camerasdefaults.json"),
              R"({"format":"posestudio.project","version":1,
                  "cameras":[{"name":"Wide","focalLengthMm":0.5,"fStop":900,"blades":2,"tiltDeg":120,"filmGrain":0.3},
                             {"focalLengthMm":24.0,"blades":9}],
                  "views":{"current":"front","front":{"roll":0.5},"isometric":{"yaw":1.0},"camera":0}})");
    d = ProjectDocument();
    const pose::SceneCamera fresh;
    check(pose::readProjectFile(path("camerasdefaults.json"), d, error) && d.cameras.size() == 2 && d.cameras[0].name == "Wide" &&
              d.cameras[0].focalLengthMm == pose::kCameraFocalMin && d.cameras[0].fStop == pose::kCameraFStopMax &&
              d.cameras[0].blades == 0 && d.cameras[0].tiltDeg == 89.9f && d.cameras[0].sensorWidthMm == fresh.sensorWidthMm &&
              d.cameras[0].position == fresh.position && d.cameras[1].focalLengthMm == 24.0f && d.cameras[1].blades == 9 &&
              d.cameras[1].name.empty(),
          "cameras: a missing value is the camera's default, one out of range is brought in, an unknown key is read past");
    check(d.views.present && d.views.current == "front" && d.views.framings[3].present && d.views.framings[3].roll == 0.5f &&
              d.views.framings[3].distance == pose::ProjectViewFraming().distance && !d.views.framings[0].present &&
              !d.views.framings[1].present,
          "views: a view the file says nothing of is not remembered, one it names keeps its defaults, an unknown view is read past");

    // The choices are saved by their keys; a project from before the exposure modes said Manual
    // with a switch; a key of a later version leaves the default; numbers are brought in.
    check(text.find("\"exposureMode\": \"manual\"") != std::string::npos && text.find("\"projection\": \"fisheye\"") != std::string::npos &&
              text.find("\"exposureMode\": \"automatic\"") != std::string::npos && text.find("\"manualExposure\"") == std::string::npos,
          "cameras: the projection and the exposure mode are written by their names");
    check(text.find("\"headlampMode\": \"on\"") != std::string::npos && text.find("\"headlampMode\": \"off\"") != std::string::npos &&
              text.find("\"headlampColor\"") != std::string::npos && text.find("\"headlampCel\": true") != std::string::npos,
          "cameras: the headlamp's mode is written by its name, with its color and its cel switch");
    writeText(path("camerasmodes.json"),
              R"({"format":"posestudio.project","version":1,
                  "cameras":[{"name":"Old manual","manualExposure":true},
                             {"name":"Old automatic","manualExposure":false},
                             {"name":"Both","manualExposure":true,"exposureMode":"aperturePriority"},
                             {"name":"Later","projection":"tiltshift","exposureMode":"shutterPriority","temperatureK":90000,
                              "tint":-4,"distortion":7,"vignetteRadius":0,"lensFlare":2}]})");
    // (The last three are the lens effects a camera carried for a day before they became the
    // scene's post processing: keys this build reads past.)
    d = ProjectDocument();
    check(pose::readProjectFile(path("camerasmodes.json"), d, error) && d.cameras.size() == 4 &&
              d.cameras[0].exposureMode == pose::CameraExposure::Manual && d.cameras[1].exposureMode == pose::CameraExposure::Automatic &&
              d.cameras[2].exposureMode == pose::CameraExposure::AperturePriority,
          "cameras: a project from before the exposure modes opens Manual where its switch was on, and a named mode wins over the switch");
    check(d.cameras.size() == 4 && d.cameras[3].projection == pose::CameraProjection::Perspective &&
              d.cameras[3].exposureMode == pose::CameraExposure::Automatic && d.cameras[3].temperatureK == pose::kCameraTemperatureMax &&
              d.cameras[3].tint == -1.0f,
          "cameras: a projection or a mode this build does not know is the default one, and the white balance's numbers are brought inside their limits");
    check(d.cameras.size() == 4 && pose::cameraExposureFactor(d.cameras[1]) == 1.0f && d.cameras[1].temperatureK == pose::kCameraDaylightK &&
              d.cameras[1].tint == 0.0f,
          "cameras: a camera saved before the white balance has none (daylight, no tint, a neutral exposure)");
    check(d.cameras.size() == 4 && d.cameras[1].headlampMode == pose::HeadlampMode::Off &&
              d.cameras[1].headlampTemperatureK == pose::kNeutralTemperatureK && !d.cameras[1].keepAimed &&
              d.cameras[1].aimModel == -1 && d.cameras[1].aimJoint.empty() &&
              d.cameras[1].headlampColor == fresh.headlampColor && d.cameras[1].headlampIntensity == fresh.headlampIntensity &&
              d.cameras[1].headlampSpecular == fresh.headlampSpecular && d.cameras[1].headlampShadow == fresh.headlampShadow &&
              !d.cameras[1].headlampCel,
          "cameras: a camera saved before the headlamp has the default one (Off, 5500 K, white, 1, full specular and shadows, no cel), and no kept aim");
    writeText(path("camerasheadlamp.json"),
              R"({"format":"posestudio.project","version":1,
                  "cameras":[{"name":"Lamp","headlampMode":"off","headlampColor":[0.5,-2,1],"headlampIntensity":99,
                              "headlampSpecular":-1,"headlampShadow":3,"headlampCel":true},
                             {"name":"Later","headlampMode":"flashlight"}]})");
    d = ProjectDocument();
    check(pose::readProjectFile(path("camerasheadlamp.json"), d, error) && d.cameras.size() == 2 &&
              d.cameras[0].headlampMode == pose::HeadlampMode::Off && d.cameras[0].headlampColor == glm::vec3(0.5f, 0.0f, 1.0f) &&
              d.cameras[0].headlampIntensity == pose::kHeadlampIntensityMax && d.cameras[0].headlampSpecular == 0.0f &&
              d.cameras[0].headlampShadow == 1.0f && d.cameras[0].headlampCel &&
              d.cameras[1].headlampMode == pose::HeadlampMode::Off,
          "cameras: the headlamp's numbers are brought inside their limits, and a mode this build does not know is Off");

    // Malformed: the whole file is rejected, and the error says which camera and which value.
    const auto has = [&](const char* part) { return error.find(part) != std::string::npos; };
    const auto rejected = [&](const char* name, const char* body) {
        writeText(path(name), std::string(R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf"}],)") + body + "}");
        ProjectDocument bad = in;
        error.clear();
        return !pose::readProjectFile(path(name), bad, error) && bad.figures.empty() && bad.cameras.empty();
    };
    check(rejected("badcamera1.json", R"("cameras":[{"name":"A"},{"name":"B","focalLengthMm":"long"}])") &&
              has("camera entry 2 of 2") && has("\"B\"") && has("\"focalLengthMm\""),
          "cameras: a bad value rejects the file and names the camera's number, its name and the value");
    check(rejected("badcamera2.json", R"("cameras":{"name":"A"})") && rejected("badcamera3.json", R"("cameras":["Camera 1"])") &&
              rejected("badcamera4.json", R"("cameras":[{"name":7}])") && rejected("badcamera5.json", R"("cameras":[{"position":[1,2]}])") &&
              rejected("badcamera6.json", R"("cameras":[{"focusDistance":1e39}])"),
          "cameras: cameras that are no list, an entry that is no object, a name that is no text, a short position and a number beyond a float each reject the file");
    check(rejected("badcamera7.json", R"("cameras":[{"projection":2}])") && has("\"projection\"") &&
              rejected("badcamera8.json", R"("cameras":[{"exposureMode":true}])") && has("\"exposureMode\"") &&
              rejected("badcamera9.json", R"("cameras":[{"manualExposure":"yes"}])") && rejected("badcamera10.json", R"("cameras":[{"temperatureK":"warm"}])"),
          "cameras: a projection or an exposure mode that is no text, an old switch that is no switch and a temperature that is no number each reject the file");
    check(rejected("badcamera11.json", R"("cameras":[{"headlampMode":1}])") && has("\"headlampMode\"") &&
              rejected("badcamera12.json", R"("cameras":[{"headlampColor":[1,1]}])") &&
              rejected("badcamera13.json", R"("cameras":[{"headlampCel":"yes"}])") &&
              rejected("badcamera14.json", R"("cameras":[{"headlampIntensity":"bright"}])") &&
              rejected("badcamera15.json", R"("cameras":[{"headlampTemperature":"warm"}])") &&
              rejected("badcamera16.json", R"("cameras":[{"keepAimed":"yes"}])") &&
              rejected("badcamera17.json", R"("cameras":[{"aimJoint":3}])") &&
              rejected("badcamera18.json", R"("cameras":[{"aimPoint":[1,2]}])"),
          "cameras: a headlamp mode that is no text, a short color, a cel switch that is no switch, an intensity or a temperature that is no number, a Keep Aimed that is no switch, an aim joint that is no text and a short aim point each reject the file");
    check(rejected("badviews1.json", R"("views":{"front":{"roll":"upright"}})") && has("views") && has("\"front\"") && has("\"roll\""),
          "views: a bad value rejects the file and names the view and the value");
    check(rejected("badviews2.json", R"("views":[])") && rejected("badviews3.json", R"("views":{"current":3})") &&
              rejected("badviews4.json", R"("views":{"top":[0,1,0]})") && rejected("badviews5.json", R"("views":{"camera":"second"})"),
          "views: views that are no object, a current view that is no text, a view that is no object and a camera that is no number each reject the file");

    // A camera that is no number is never written.
    ProjectDocument broken = in;
    broken.cameras[0].focalLengthMm = std::numeric_limits<float>::quiet_NaN();
    std::string why;
    check(!pose::writeProjectFile(path("nancamera.pss"), broken, &why) && !why.empty(),
          "cameras: a camera with a value that is no number is not written, and the writer says why");
}

/// The post processing (postsettings.h): the lens effects, the bloom and the film grain are the
/// scene's, saved as one object, each value by its key.
void checkPostProcessing() {
    std::string error;

    // Every setting, there and back.
    ProjectDocument in = makeDoc();
    float           value = 0.03125f;
    for (const pose::PostField& field : pose::kPostFields) {
        // (A value inside every field's range that differs from field to field and from its default.)
        in.post.*field.member = field.min + (field.max - field.min) * value;
        value += 0.03125f;
    }
    // The colors (each its own), the grain's switch and the color LUT's file.
    float shade = 0.125f;
    for (const pose::PostColor& color : pose::kPostColors) {
        in.post.*color.member = glm::vec3(shade, 1.0f - shade, 0.5f + shade * 0.25f);
        shade += 0.125f;
    }
    in.post.coloredGrain = true;
    in.post.lutPath = "D:/Looks/Warm Film.cube";
    ProjectDocument out;
    const bool      written = pose::writeProjectFile(path("post.pss"), in);
    const bool      read = written && pose::readProjectFile(path("post.pss"), out, error);
    bool            back = read;
    bool            moved = true;
    const pose::PostSettings fresh;
    for (const pose::PostField& field : pose::kPostFields) {
        back = back && out.post.*field.member == in.post.*field.member;
        moved = moved && in.post.*field.member != fresh.*field.member;
    }
    check(back && moved, "post processing: every number comes back (the adjustments, the lens effects, the bloom, the enhancement, the grain)");
    bool colorsBack = read;
    bool colorsMoved = true;
    for (const pose::PostColor& color : pose::kPostColors) {
        colorsBack = colorsBack && out.post.*color.member == in.post.*color.member;
        colorsMoved = colorsMoved && in.post.*color.member != fresh.*color.member;
    }
    check(colorsBack && colorsMoved, "post processing: the three tints, the bloom's and the halation's colors come back, each its own");
    check(read && out.post.coloredGrain && out.post.lutPath == "D:/Looks/Warm Film.cube" && out.post == in.post,
          "post processing: the colored grain's switch and the color LUT's file come back");
    const std::string text = written ? fileBytes(path("post.pss")) : std::string();
    check(text.find("\"lut\"") != std::string::npos && text.find("\"shadowTint\"") != std::string::npos &&
              text.find("\"halationTint\"") != std::string::npos && text.find("\"coloredGrain\"") != std::string::npos &&
              text.find("\"exposure\"") != std::string::npos && text.find("\"clarity\"") != std::string::npos,
          "post processing: the file names the LUT, the colors, the switch and the new numbers by their keys");
    {
        // No LUT chosen: the file says nothing of one, and none is read.
        ProjectDocument plain = makeDoc();
        ProjectDocument plainOut = in;
        const bool      ok = pose::writeProjectFile(path("postplain.pss"), plain) && pose::readProjectFile(path("postplain.pss"), plainOut, error);
        check(ok && fileBytes(path("postplain.pss")).find("\"lut\"") == std::string::npos && plainOut.post.lutPath.empty() &&
                  !plainOut.post.coloredGrain && plainOut.post == fresh,
              "post processing: with no LUT chosen the file names none, and the defaults come back as the defaults");
    }
    check(text.find("\"postProcessing\"") != std::string::npos && text.find("\"bloomThreshold\"") != std::string::npos &&
              text.find("\"grainSize\"") != std::string::npos && text.find("\"lensFlare\"") != std::string::npos,
          "post processing: the file names them under \"postProcessing\", by the settings' own keys");
    check(read && out.figures.size() == in.figures.size() && out.lights == in.lights, "post processing: ... and the rest of the document with them");

    // A project from before it: the defaults (no lens effect, no grain, the bloom the viewport
    // always had), whatever the document read into held.
    writeText(path("nopost.json"), R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf"}]})");
    ProjectDocument d = in;
    bool            defaults = pose::readProjectFile(path("nopost.json"), d, error);
    for (const pose::PostField& field : pose::kPostFields) {
        defaults = defaults && d.post.*field.member == fresh.*field.member;
    }
    defaults = defaults && d.post == fresh && d.post.lutPath.empty() && !d.post.coloredGrain && d.post.shadowTint == glm::vec3(1.0f);
    check(defaults && fresh.bloomStrength == 0.35f && fresh.filmGrain == 0.0f && fresh.distortion == 0.0f,
          "post processing: a project that says nothing of it opens with the defaults");

    // A missing value is the default, one out of range is brought in, an unknown key is read past.
    writeText(path("postpartial.json"),
              R"({"format":"posestudio.project","version":1,
                  "postProcessing":{"filmGrain":7,"bloomRadius":-3,"distortion":-9,"vignetteStrength":0.5,"halation":0.25}})");
    d = ProjectDocument();
    check(pose::readProjectFile(path("postpartial.json"), d, error) && d.post.filmGrain == 1.0f && d.post.bloomRadius == 0.25f &&
              d.post.distortion == -1.0f && d.post.vignetteStrength == 0.5f && d.post.grainSize == fresh.grainSize &&
              d.post.bloomStrength == fresh.bloomStrength && d.post.vignetteRadius == fresh.vignetteRadius,
          "post processing: a missing value is the default, one out of range is brought in, an unknown key is read past");

    // Malformed: the whole file is rejected, and the error says which value.
    const auto has = [&](const char* part) { return error.find(part) != std::string::npos; };
    const auto rejected = [&](const char* name, const char* body) {
        writeText(path(name), std::string(R"({"format":"posestudio.project","version":1,"figures":[{"source":"/x.duf"}],)") + body + "}");
        ProjectDocument bad = in;
        error.clear();
        return !pose::readProjectFile(path(name), bad, error) && bad.figures.empty();
    };
    check(rejected("badpost1.json", R"("postProcessing":{"bloomStrength":"strong"})") && has("postProcessing") && has("\"bloomStrength\""),
          "post processing: a bad value rejects the file and names the value");
    check(rejected("badpost5.json", R"("postProcessing":{"lut":7})") && has("\"lut\""),
          "post processing: a LUT that is no file's path rejects the file and says so");
    check(rejected("badpost6.json", R"("postProcessing":{"shadowTint":[1,0]})") && rejected("badpost7.json", R"("postProcessing":{"bloomTint":"blue"})") &&
              rejected("badpost8.json", R"("postProcessing":{"coloredGrain":1})"),
          "post processing: a color of two numbers, a color that is a word and a switch that is a number each reject the file");
    {
        // A color out of range is brought in; a project that names some of the new keys keeps the rest at their defaults.
        writeText(path("postcolors.json"),
                  R"({"format":"posestudio.project","version":1,
                      "postProcessing":{"highlightTint":[4,-2,0.5],"exposure":99,"hue":-720,"lut":"C:/a b/Look.cube","coloredGrain":true}})");
        ProjectDocument c;
        check(pose::readProjectFile(path("postcolors.json"), c, error) && c.post.highlightTint == glm::vec3(1.0f, 0.0f, 0.5f) &&
                  c.post.exposure == 5.0f && c.post.hue == -180.0f && c.post.lutPath == "C:/a b/Look.cube" && c.post.coloredGrain &&
                  c.post.shadowTint == fresh.shadowTint && c.post.halationTint == fresh.halationTint && c.post.saturation == 1.0f,
              "post processing: a color and a number out of range are brought in, and what is not named keeps its default");
    }
    check(rejected("badpost2.json", R"("postProcessing":[0.5])") && rejected("badpost3.json", R"("postProcessing":{"filmGrain":true})") &&
              rejected("badpost4.json", R"("postProcessing":{"grainSize":1e39})"),
          "post processing: settings that are no object, a switch where a number belongs and a number beyond a float each reject the file");

    // A setting that is no number is never written.
    ProjectDocument broken = in;
    broken.post.bloomRadius = std::numeric_limits<float>::quiet_NaN();
    std::string why;
    check(!pose::writeProjectFile(path("nanpost.pss"), broken, &why) && !why.empty(),
          "post processing: a setting that is no number is not written, and the writer says why");
}

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {{"--keep", 1}}, kUsage); code >= 0) {
        return code;
    }
    const char* keep = argc >= 3 ? argv[2] : nullptr; // (--keep <folder>: the one mode there is)
    const checktool::TempDir run("project-file-check", keep); // (removed when main returns, unless kept)
    if (!run.valid()) {
        return checktool::exitCode();
    }
    g_dir = run.path();
    try {
        checkRoundTrip();
        checkRejections();
        checkErrorsSayWhere();
        checkForwardCompatibility();
        checkForeignNames();
        checkNamedValues();
        checkValueRanges();
        checkPoseFile();
        checkSaving();
        checkEveryMaterialValue();
        checkCartoonStyles();
        checkCameras();
        checkPostProcessing();
        checkOutline();
        checkView();
    } catch (const std::exception& e) {
        check(false, (std::string("the checks stopped: ") + e.what()).c_str());
    }
    // (Never 0 for a run in which nothing was checked; and a count past 255 must not wrap to 0
    // where an exit status is eight bits: checktool.h.)
    return checktool::finish();
}
