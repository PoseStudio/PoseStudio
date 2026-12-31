// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file projectfile.cpp
 * @brief The `.pss` project file reader/writer. See projectfile.h.
 */

#include "projectfile.h"

#include "materialjson.h" // the material's own JSON: shared with the .psm material file
#include "shademode.h"    // kShadeModes: the names a document stores the viewport's shade mode by
#include "textfile.h"     // utf8Path, writeTextFileSafely: a path is UTF-8, a save replaces the file in one step

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace pose {

namespace {

using nlohmann::json;

/// The document's format marker and the highest version this build reads (a higher one is
/// rejected: we don't guess what a newer file means).
constexpr const char* kFormatMarker = "posestudio.project";
constexpr int         kVersion      = 1;

/// Wraps an angle into [-360, 360] (fmod keeps the sign) — the posefile.h convention, so a
/// hand-edited file can't feed an absurd angle to the limit clamp downstream.
float wrapDegrees(float v) { return std::fmod(v, 360.0f); }

/// Reads @p j's [x, y, z] into @p out, wrapping each channel into [-360, 360].
bool readVec3Degrees(const json& j, glm::vec3& out) {
    if (!readJsonVec3(j, out)) {
        return false;
    }
    out = glm::vec3(wrapDegrees(out.x), wrapDegrees(out.y), wrapDegrees(out.z));
    return true;
}

/// Reads @p j's [x, y, z, w] into a unit quaternion @p out. False if it isn't a four-number array,
/// any value is non-finite, or the length is zero (a degenerate rotation can't be normalized).
bool readQuat(const json& j, glm::vec4& out) {
    if (!j.is_array() || j.size() != 4) {
        return false;
    }
    float v[4];
    for (int i = 0; i < 4; ++i) {
        if (!j[static_cast<std::size_t>(i)].is_number()) {
            return false;
        }
        v[i] = j[static_cast<std::size_t>(i)].get<float>();
    }
    const glm::vec4 q(v[0], v[1], v[2], v[3]);
    const float len = glm::length(q);
    if (!std::isfinite(len) || len <= 0.0f) {
        return false;
    }
    out = q / len; // normalize: a hand-edited file may carry a slightly off length
    return true;
}

/// Reads one lighting dial by field name. Absent keeps the struct's default (a file from an
/// older build simply lacks the new dial); present but non-numeric, non-finite or past a
/// float's range rejects the file.
bool readSetting(const json& j, const char* field, float& out) { return readJsonFloat(j, field, out); }

/// … and a dial that is a whole number (the backdrop's mode): one that an int does not hold
/// rejects the file too.
bool readSetting(const json& j, const char* field, int& out) {
    const auto it = j.find(field);
    if (it == j.end()) {
        return true;
    }
    if (!it->is_number()) {
        return false;
    }
    const double v = it->get<double>();
    if (!std::isfinite(v) || v < -2147483648.0 || v > 2147483647.0) {
        return false;
    }
    out = static_cast<int>(v);
    return true;
}

// WHERE A FILE IS WRONG. The readers below return false for the first value they cannot take,
// and say WHICH in @p at — a few words that finish the sentence "malformed <section> entry: …"
// (readProjectFile adds the entry's number and name): a project edited by hand with one bad
// value used to answer "malformed figure entry" for a file of twenty figures.

/// `"key"`, as an error names a value. (Not called `quoted`: an unqualified call with a
/// std::string would find std::quoted.)
std::string inQuotes(const std::string& key) { return "\"" + key + "\""; }

/// readSetting / readJsonBool, saying which key was malformed.
template <typename T>
bool readNamed(const json& j, const char* key, T& out, std::string& at) {
    if (readSetting(j, key, out)) {
        return true;
    }
    at = inQuotes(key) + " is not a number this value can take";
    return false;
}
bool readNamed(const json& j, const char* key, bool& out, std::string& at) {
    if (readJsonBool(j, key, out)) {
        return true;
    }
    at = inQuotes(key) + " is not true or false";
    return false;
}

/// The array @p key of @p j as three finite numbers into @p out (absent: left as it is).
bool readNamedVec3(const json& j, const char* key, glm::vec3& out, std::string& at) {
    const auto it = j.find(key);
    if (it == j.end() || readJsonVec3(*it, out)) {
        return true;
    }
    at = inQuotes(key) + " is not three finite numbers";
    return false;
}

/// The text @p key of @p j into @p out (absent: left as it is); anything but text rejects the file.
bool readNamedText(const json& j, const char* key, std::string& out, std::string& at) {
    const auto it = j.find(key);
    if (it == j.end()) {
        return true;
    }
    if (!it->is_string()) {
        at = inQuotes(key) + " is not text";
        return false;
    }
    out = it->get<std::string>();
    return true;
}

/// THE OUTLINE of one entry (sceneoutline.h): the object `outline` — the collection the Scene
/// panel files the entry in, its place there, and its two visibility switches. Absent (every
/// project from before the panel): the slot is left as it is and @p present says so.
bool readOutline(const json& j, OutlineSlot& slot, bool* present, std::string& at) {
    if (present != nullptr) {
        *present = false;
    }
    const auto it = j.find("outline");
    if (it == j.end()) {
        return true;
    }
    if (!it->is_object()) {
        at = "\"outline\" is not an object";
        return false;
    }
    if (present != nullptr) {
        *present = true;
    }
    return readNamed(*it, "collection", slot.collection, at) && readNamed(*it, "order", slot.order, at) &&
           readNamed(*it, "hiddenViewport", slot.hiddenViewport, at) &&
           readNamed(*it, "hiddenRender", slot.hiddenRender, at) && readNamed(*it, "unselectable", slot.unselectable, at);
}

/// … and written.
json outlineToJson(const OutlineSlot& slot) {
    return {{"collection", slot.collection},
            {"order", slot.order},
            {"hiddenViewport", slot.hiddenViewport},
            {"hiddenRender", slot.hiddenRender},
            {"unselectable", slot.unselectable}};
}

/// One of the Scene panel's collections: `id` (a whole number, 0 the first collection), `name`,
/// `order` (its place among the collections, which are flat) and the two switches. (A `parent`
/// key, which a build of one day wrote, is passed over: such a collection stands beside the others.)
bool readCollection(const json& j, OutlineCollection& collection, std::string& at) {
    if (!j.is_object()) {
        at = "it is not an object";
        return false;
    }
    return readNamed(j, "id", collection.id, at) && readNamedText(j, "name", collection.name, at) &&
           readNamed(j, "order", collection.order, at) &&
           readNamed(j, "hiddenViewport", collection.hiddenViewport, at) &&
           readNamed(j, "hiddenRender", collection.hiddenRender, at) &&
           readNamed(j, "unselectable", collection.unselectable, at);
}

/// The environment's `settings` object: every LightingSettings dial by its key from the
/// settings' own tables (lightingsettings.h; absent = default).
bool readLightingSettings(const json& j, LightingSettings& s, std::string& at) {
    if (!j.is_object()) {
        at = "\"settings\" is not an object";
        return false;
    }
    for (const LightingFloat& dial : kLightingFloats) {
        if (!readNamed(j, dial.key, s.*dial.member, at)) {
            return false;
        }
    }
    for (const LightingSwitch& dial : kLightingSwitches) {
        if (!readNamed(j, dial.key, s.*dial.member, at)) {
            return false;
        }
    }
    for (const LightingChoice& dial : kLightingChoices) {
        if (!readNamed(j, dial.key, s.*dial.member, at)) {
            return false;
        }
    }
    return true;
}

/// The Materials tab's per-zone edits of @p j's `materials` list (a figure's, an attachment's):
/// each entry names its zone and carries the zone's values (a non-numeric or non-finite one
/// rejects the file, as everywhere). Which of them the entry NAMES is kept beside them: an absent
/// value reads as the struct's default here, and the loader gives the zone its own imported value
/// for it instead (ProjectMaterial::named). Absent = no edits. False with @p at saying why.
bool readMaterials(const json& j, std::vector<ProjectMaterial>& out, std::string& at) {
    const auto materialsIt = j.find("materials");
    if (materialsIt == j.end()) {
        return true;
    }
    if (!materialsIt->is_array()) {
        at = "\"materials\" is not a list";
        return false;
    }
    std::size_t entryNumber = 0;
    for (const json& entry : *materialsIt) {
        ++entryNumber;
        const std::string which = "material entry " + std::to_string(entryNumber);
        if (!entry.is_object()) {
            at = which + " is not an object";
            return false;
        }
        const auto zoneIt = entry.find("zone");
        if (zoneIt == entry.end() || !zoneIt->is_string()) {
            at = which + " names no \"zone\"";
            return false;
        }
        ProjectMaterial m;
        m.zone = zoneIt->get<std::string>();
        std::string badKey; // (the key the material's codec stopped at: "roughness", "overlays[1].opacity")
        if (!materialFromJson(entry, m.params, m.textures, &badKey)) {
            at = which + " (zone " + inQuotes(m.zone) + ")" +
                 (badKey.empty() ? std::string(" holds a value") : ": " + inQuotes(badKey) + " is a value") +
                 " of the wrong kind, or one that is no finite number";
            return false;
        }
        // (A `null` is a value the file does NOT have — the codec reads it as absent and keeps
        // what is there — so it is not among the named: named, the zone would have been given
        // the struct's default for it, where the re-imported zone's own value is meant.)
        for (const auto& item : entry.items()) {
            if (!item.value().is_null()) {
                m.named.push_back(item.key());
            }
        }
        out.push_back(std::move(m));
    }
    return true;
}

/// One figure entry: `source` (a non-empty string), `attachments` (the pieces fitted onto it), `pose` rows of [name, rx, ry, rz], `pins`
/// names, `joinedPins` (pairs of names, or objects with their moved pin points), `rootTranslation`, and the `transform` TRS. A malformed row rejects the WHOLE file;
/// @p at says which part it was (fig.source is filled first, for the caller's message).
bool readFigure(const json& j, ProjectFigure& fig, std::string& at) {
    if (!j.is_object()) {
        at = "it is not an object";
        return false;
    }
    const auto sourceIt = j.find("source");
    if (sourceIt == j.end() || !sourceIt->is_string() || sourceIt->get<std::string>().empty()) {
        at = "it names no \"source\" file";
        return false;
    }
    fig.source = sourceIt->get<std::string>();
    // The Scene panel's name and place (absent in a file from before the panel).
    if (!readNamedText(j, "name", fig.name, at) || !readOutline(j, fig.outline, &fig.outlined, at)) {
        return false;
    }

    // What is attached to the figure (absent in a file from before 2026-12-18): a list of objects,
    // each the file fitted onto her ("source", a non-empty string) and its zones' edits
    // ("materials", read as a figure's).
    const auto attachmentsIt = j.find("attachments");
    if (attachmentsIt != j.end()) {
        if (!attachmentsIt->is_array()) {
            at = "\"attachments\" is not a list";
            return false;
        }
        std::size_t number = 0;
        for (const json& entry : *attachmentsIt) {
            ++number;
            const std::string which = "attachment " + std::to_string(number);
            if (!entry.is_object()) {
                at = which + " is not an object";
                return false;
            }
            const auto attachedIt = entry.find("source");
            if (attachedIt == entry.end() || !attachedIt->is_string() || attachedIt->get<std::string>().empty()) {
                at = which + " names no \"source\" file";
                return false;
            }
            ProjectAttachment attachment;
            attachment.source = attachedIt->get<std::string>();
            std::string inner;
            if (!readNamedText(entry, "name", attachment.name, inner) ||
                !readOutline(entry, attachment.outline, &attachment.outlined, inner)) {
                at = which + ": " + inner;
                return false;
            }
            if (!readMaterials(entry, attachment.materials, inner)) {
                at = which + ": " + inner;
                return false;
            }
            fig.attachments.push_back(std::move(attachment));
        }
    }

    const auto poseIt = j.find("pose");
    if (poseIt != j.end()) {
        if (!poseIt->is_array()) {
            at = "\"pose\" is not a list";
            return false;
        }
        std::size_t rowNumber = 0;
        for (const json& row : *poseIt) {
            ++rowNumber;
            // The row is [name, rx, ry, rz] — the angle triple is the last three cells.
            glm::vec3 v;
            if (!row.is_array() || row.size() != 4 || !row[0].is_string() ||
                !readVec3Degrees(json::array({row[1], row[2], row[3]}), v)) {
                at = "pose row " + std::to_string(rowNumber) + " is not a bone's name and three finite numbers";
                return false;
            }
            fig.pose.emplace_back(row[0].get<std::string>(), v);
        }
    }

    const auto pinsIt = j.find("pins");
    if (pinsIt != j.end()) {
        if (!pinsIt->is_array()) {
            at = "\"pins\" is not a list";
            return false;
        }
        for (const json& name : *pinsIt) {
            if (!name.is_string()) {
                at = "\"pins\" holds something that is no bone's name";
                return false;
            }
            fig.pins.push_back(name.get<std::string>());
        }
    }

    // The joined pins (absent in a file from before 2026-12-03): each a [bone, bone] pair — both
    // ends at their joints — or, where a PIN POINT was moved, an object: "joints" the pair, and
    // "pointA" / "pointB" (either may be absent: that end is at its joint) the bone that carries
    // the point with its offset from that bone's joint, in the bone's frame.
    const auto joinedIt = j.find("joinedPins");
    if (joinedIt != j.end()) {
        if (!joinedIt->is_array()) {
            at = "\"joinedPins\" is not a list";
            return false;
        }
        const auto readPair = [](const json& pair, ProjectJoinedPin& pin) {
            if (!pair.is_array() || pair.size() != 2 || !pair[0].is_string() || !pair[1].is_string()) {
                return false;
            }
            pin.a = pair[0].get<std::string>();
            pin.b = pair[1].get<std::string>();
            return true;
        };
        const auto readPoint = [](const json& entry, const char* key, std::string& bone, glm::vec3& offset) {
            const auto it = entry.find(key);
            if (it == entry.end()) {
                return true; // (at its joint)
            }
            if (!it->is_object() || !it->contains("bone") || !(*it)["bone"].is_string() || !it->contains("offset") ||
                !readJsonVec3((*it)["offset"], offset)) {
                return false;
            }
            bone = (*it)["bone"].get<std::string>();
            return !bone.empty();
        };
        for (const json& entry : *joinedIt) {
            ProjectJoinedPin pin;
            if (entry.is_object()) {
                if (!entry.contains("joints") || !readPair(entry["joints"], pin)) {
                    at = "\"joinedPins\" holds an entry whose \"joints\" is no pair of bone names";
                    return false;
                }
                if (!readPoint(entry, "pointA", pin.pointBoneA, pin.pointOffsetA) ||
                    !readPoint(entry, "pointB", pin.pointBoneB, pin.pointOffsetB)) {
                    at = "\"joinedPins\" holds a pin point that is no bone name with an [x, y, z] offset";
                    return false;
                }
            } else if (!readPair(entry, pin)) {
                at = "\"joinedPins\" holds something that is no pair of bone names";
                return false;
            }
            fig.joinedPins.push_back(std::move(pin));
        }
    }

    // The Materials tab's per-zone edits (readMaterials).
    if (!readMaterials(j, fig.materials, at)) {
        return false;
    }

    const auto rootBoneIt = j.find("rootBone");
    if (rootBoneIt != j.end()) {
        if (!rootBoneIt->is_string()) {
            at = "\"rootBone\" is not a bone's name";
            return false;
        }
        fig.rootBone = rootBoneIt->get<std::string>();
    }

    if (!readNamedVec3(j, "rootTranslation", fig.rootTranslation, at)) {
        return false;
    }

    const auto transformIt = j.find("transform");
    if (transformIt != j.end()) {
        if (!transformIt->is_object()) {
            at = "\"transform\" is not an object";
            return false;
        }
        const json& t = *transformIt;
        if (!readNamedVec3(t, "translation", fig.translation, at)) {
            return false;
        }
        const auto ro = t.find("rotation");
        if (ro != t.end() && !readQuat(*ro, fig.rotation)) {
            at = "\"rotation\" is not a quaternion of four finite numbers";
            return false;
        }
        if (!readNamedVec3(t, "scale", fig.scale, at)) {
            return false;
        }
    }

    return true;
}

/// The `environment` object: `hdri` path + the `settings` dials (+ the image backdrop's picture).
bool readEnvironment(const json& j, ProjectEnvironment& env, std::string& at) {
    if (!j.is_object()) {
        at = "it is not an object";
        return false;
    }
    const auto hdriIt = j.find("hdri");
    if (hdriIt != j.end()) {
        if (!hdriIt->is_string()) {
            at = "\"hdri\" is not a file's path";
            return false;
        }
        env.hdri = hdriIt->get<std::string>();
    }
    const auto backdropIt = j.find("backdropImage");
    if (backdropIt != j.end()) {
        if (!backdropIt->is_string()) {
            at = "\"backdropImage\" is not a file's path";
            return false;
        }
        env.backdropImage = backdropIt->get<std::string>();
    }
    const auto settingsIt = j.find("settings");
    if (settingsIt != j.end() && !readLightingSettings(*settingsIt, env.settings, at)) {
        return false;
    }
    return true;
}

/// One light object (scenelight.h): every field by name, absent = the struct's default; a kind
/// this build does not know keeps Point. False on a value of the wrong type or a non-finite one
/// (@p at: which; light.name is filled first, for the caller's message).
bool readLight(const json& j, SceneLight& light, std::string& at) {
    if (!j.is_object()) {
        at = "it is not an object";
        return false;
    }
    if (const auto it = j.find("name"); it != j.end()) {
        if (!it->is_string()) {
            at = "\"name\" is not text";
            return false;
        }
        light.name = it->get<std::string>();
    }
    if (const auto it = j.find("kind"); it != j.end()) {
        if (!it->is_string()) {
            at = "\"kind\" is not text";
            return false;
        }
        light.kind = LightKind::Point;
        lightKindFromKey(it->get<std::string>(), light.kind); // (scenelight.h's keys: "point", "spot", "area", "sun")
    }
    const bool ok = readNamedVec3(j, "position", light.position, at) && readNamedVec3(j, "color", light.color, at) &&
                    readNamed(j, "temperature", light.temperatureK, at) && readNamed(j, "enabled", light.enabled, at) &&
                    readNamed(j, "turnDeg", light.turnDeg, at) && readNamed(j, "tiltDeg", light.tiltDeg, at) &&
                    readNamed(j, "intensity", light.intensity, at) && readNamed(j, "radius", light.radius, at) &&
                    readNamed(j, "coneDeg", light.coneDeg, at) && readNamed(j, "blend", light.blend, at) &&
                    readNamed(j, "width", light.width, at) && readNamed(j, "height", light.height, at) &&
                    readNamed(j, "sunAngleDeg", light.sunAngleDeg, at) && readNamed(j, "castShadow", light.castShadow, at);
    // (A temperature out of the range every reader holds it to is brought into it: absent, 5500 K — white.)
    light.temperatureK = std::clamp(light.temperatureK, kTemperatureMinK, kTemperatureMaxK);
    // (The Scene panel's place and switches: absent, the first collection, shown.)
    return ok && readOutline(j, light.outline, nullptr, at);
}

/// The `postProcessing` object (postsettings.h): every setting by its key from the settings' own
/// table. Absent keeps the default; a value of the wrong type or a non-finite one rejects the
/// file (@p at: which); one out of its range is brought into it.
bool readPost(const json& j, PostSettings& post, std::string& at) {
    if (!j.is_object()) {
        at = "it is not an object";
        return false;
    }
    for (const PostField& field : kPostFields) {
        if (!readNamed(j, field.key, post.*field.member, at)) {
            return false;
        }
    }
    for (const PostColor& color : kPostColors) {
        if (!readNamedVec3(j, color.key, post.*color.member, at)) {
            return false;
        }
    }
    if (!readNamed(j, kPostColoredGrainKey, post.coloredGrain, at)) {
        return false;
    }
    // The color LUT by its file's path ("" or absent: none).
    if (const auto lutIt = j.find(kPostLutKey); lutIt != j.end()) {
        if (!lutIt->is_string()) {
            at = std::string("\"") + kPostLutKey + "\" is not a file's path";
            return false;
        }
        post.lutPath = lutIt->get<std::string>();
    }
    post = clampedPostSettings(post);
    return true;
}

/// The `cartoon` object (toonsettings.h): every scalar and color by its key from the settings'
/// own tables, the three switches by name. Absent keeps the default; a value of the wrong type
/// or a non-finite one rejects the file (@p at: which); one out of its range is brought into it.
bool readToon(const json& j, ToonSettings& toon, std::string& at) {
    if (!j.is_object()) {
        at = "it is not an object";
        return false;
    }
    for (const ToonField& field : kToonFields) {
        if (!readNamed(j, field.key, toon.*field.member, at)) {
            return false;
        }
    }
    for (const ToonColor& color : kToonColors) {
        if (!readNamedVec3(j, color.key, toon.*color.member, at)) {
            return false;
        }
    }
    if (!readNamed(j, "pattern", toon.pattern, at) || !readNamed(j, "lines", toon.lines, at) ||
        !readNamed(j, "paperBackground", toon.paperBackground, at) || !readNamed(j, "irisCustom", toon.irisCustom, at)) {
        return false;
    }
    toon = clampedToonSettings(toon);
    return true;
}

/// The `view` object: how the scene was looked at — today its `shadeMode`, the shading picker
/// row's NAME. Absent keeps "" (nothing said: whoever opens the document shows the default
/// mode); a name is kept AS WRITTEN, known to this build or not (a mode a newer build has is
/// no error: projectShadeModeRow tells, and the opener shows the default and says so); anything
/// that is not text rejects the file, like every other malformed value (@p at: which).
bool readView(const json& j, ProjectView& view, std::string& at) {
    if (!j.is_object()) {
        at = "it is not an object";
        return false;
    }
    if (const auto it = j.find("shadeMode"); it != j.end()) {
        if (!it->is_string()) {
            at = "\"shadeMode\" is not a shading mode's name";
            return false;
        }
        view.shadeMode = it->get<std::string>();
    }
    return true;
}

/// One of a camera's choices, saved by its KEY (@p keys, @p count of them): absent = @p out as
/// it is, a key this build does not know likewise (a newer build's projection opens as the
/// default one); false on a value that is no text.
template <typename Choice>
bool readCameraChoice(const json& j, const char* name, const char* const* keys, int count, Choice& out, std::string& at) {
    const auto it = j.find(name);
    if (it == j.end()) {
        return true;
    }
    if (!it->is_string()) {
        at = std::string("\"") + name + "\" is not text";
        return false;
    }
    const std::string key = it->get<std::string>();
    for (int i = 0; i < count; ++i) {
        if (key == keys[i]) {
            out = static_cast<Choice>(i);
        }
    }
    return true;
}

/// One scene camera (scenecamera.h): every field by name, absent = the struct's default; a value
/// out of its range is brought into it (clampedCamera). False on a value of the wrong type or a
/// non-finite one (@p at: which; camera.name is filled first, for the caller's message).
/// (`manualExposure`, a switch, is how a project saved before the exposure MODES said Manual:
/// read where the file names no `exposureMode`.)
bool readSceneCamera(const json& j, SceneCamera& camera, std::string& at) {
    if (!j.is_object()) {
        at = "it is not an object";
        return false;
    }
    if (const auto it = j.find("name"); it != j.end()) {
        if (!it->is_string()) {
            at = "\"name\" is not text";
            return false;
        }
        camera.name = it->get<std::string>();
    }
    const bool read =
        readNamedVec3(j, "position", camera.position, at) && readNamed(j, "turnDeg", camera.turnDeg, at) &&
        readNamed(j, "tiltDeg", camera.tiltDeg, at) && readNamed(j, "rollDeg", camera.rollDeg, at) &&
        readNamed(j, "focalLengthMm", camera.focalLengthMm, at) && readNamed(j, "sensorWidthMm", camera.sensorWidthMm, at) &&
        readNamed(j, "shiftX", camera.shiftX, at) && readNamed(j, "shiftY", camera.shiftY, at) &&
        readNamed(j, "clipNear", camera.clipNear, at) && readNamed(j, "clipFar", camera.clipFar, at) &&
        readNamed(j, "depthOfField", camera.depthOfField, at) && readNamed(j, "fStop", camera.fStop, at) &&
        readNamed(j, "focusDistance", camera.focusDistance, at) && readNamed(j, "blades", camera.blades, at) &&
        readNamed(j, "bladeRotationDeg", camera.bladeRotationDeg, at) && readNamed(j, "anamorphic", camera.anamorphic, at) &&
        readNamed(j, "shutterSpeed", camera.shutterSpeed, at) &&
        readNamed(j, "iso", camera.iso, at) && readNamed(j, "exposureCompensation", camera.exposureCompensation, at) &&
        readNamed(j, "bladeCurvature", camera.bladeCurvature, at) && readNamed(j, "temperatureK", camera.temperatureK, at) &&
        readNamed(j, "tint", camera.tint, at) &&
        readCameraChoice(j, "projection", kCameraProjectionKeys, kCameraProjectionCount, camera.projection, at) &&
        readCameraChoice(j, "exposureMode", kCameraExposureKeys, kCameraExposureCount, camera.exposureMode, at) &&
        // KEEP AIMED (absent in a project saved before it: off, aimed at nothing)
        readNamed(j, "keepAimed", camera.keepAimed, at) && readNamed(j, "aimModel", camera.aimModel, at) &&
        readNamedVec3(j, "aimPoint", camera.aimPoint, at) &&
        // THE HEADLAMP (absent in a project saved before it: Off, 5500 K, white, 1, 1, 100 %, no cel)
        readCameraChoice(j, "headlampMode", kHeadlampModeKeys, kHeadlampModeCount, camera.headlampMode, at) &&
        readNamed(j, "headlampTemperature", camera.headlampTemperatureK, at) &&
        readNamedVec3(j, "headlampColor", camera.headlampColor, at) &&
        readNamed(j, "headlampIntensity", camera.headlampIntensity, at) &&
        readNamed(j, "headlampSpecular", camera.headlampSpecular, at) &&
        readNamed(j, "headlampShadow", camera.headlampShadow, at) && readNamed(j, "headlampCel", camera.headlampCel, at) &&
        // THE SCENE PANEL's place and switches (absent: the first collection, shown)
        readOutline(j, camera.outline, nullptr, at);
    if (!read) {
        return false;
    }
    if (const auto it = j.find("aimJoint"); it != j.end()) {
        if (!it->is_string()) {
            at = "\"aimJoint\" is not text";
            return false;
        }
        camera.aimJoint = it->get<std::string>();
    }
    if (j.find("exposureMode") == j.end()) {
        bool manual = false;
        if (!readNamed(j, "manualExposure", manual, at)) {
            return false;
        }
        if (manual) {
            camera.exposureMode = CameraExposure::Manual;
        }
    }
    camera = clampedCamera(camera);
    return true;
}

/// The `views` object: `current` (a view's key, or "camera" with `camera`, an index) and one
/// object per view that says where it stood. A key this build does not know is passed over; a
/// value of the wrong type or a non-finite one rejects the file (@p at: which).
bool readViews(const json& j, ProjectViews& views, std::string& at) {
    if (!j.is_object()) {
        at = "it is not an object";
        return false;
    }
    views.present = true;
    if (const auto it = j.find("current"); it != j.end()) {
        if (!it->is_string()) {
            at = "\"current\" is not text";
            return false;
        }
        views.current = it->get<std::string>();
    }
    if (!readNamed(j, "camera", views.camera, at)) {
        return false;
    }
    for (int slot = 0; slot < kProjectViewCount; ++slot) {
        const auto it = j.find(kProjectViewKeys[slot]);
        if (it == j.end()) {
            continue;
        }
        ProjectViewFraming& framing = views.framings[static_cast<std::size_t>(slot)];
        std::string         inner;
        if (!it->is_object()) {
            inner = "it is not an object";
        } else if (readNamedVec3(*it, "target", framing.target, inner) && readNamed(*it, "yaw", framing.yaw, inner) &&
                   readNamed(*it, "pitch", framing.pitch, inner) && readNamed(*it, "distance", framing.distance, inner) &&
                   readNamed(*it, "roll", framing.roll, inner)) {
            framing.present = true;
            continue;
        }
        at = inQuotes(kProjectViewKeys[slot]) + ": " + inner;
        return false;
    }
    return true;
}

/// The `camera` object: target + yaw/pitch/distance/ortho (@p at: which value was malformed).
bool readCamera(const json& j, ProjectCamera& cam, std::string& at) {
    if (!j.is_object()) {
        at = "it is not an object";
        return false;
    }
    // (Absent keeps the struct's default; non-numeric or no finite float rejects the file.)
    return readNamedVec3(j, "target", cam.target, at) && readNamed(j, "yaw", cam.yaw, at) &&
           readNamed(j, "pitch", cam.pitch, at) && readNamed(j, "distance", cam.distance, at) &&
           readNamed(j, "ortho", cam.ortho, at);
}

/// SCENE-6's walk: where in the document @p j (at @p where, a JSON pointer) a number is not
/// finite; "" when every number is. The serializer writes such a number as `null`, and the
/// reader then refuses the whole file: a document that holds one is not written.
std::string firstNonFinite(const json& j, const std::string& where) {
    if (j.is_number_float()) {
        return std::isfinite(j.get<double>()) ? std::string() : (where.empty() ? std::string("/") : where);
    }
    if (j.is_object()) {
        for (const auto& item : j.items()) {
            const std::string found = firstNonFinite(item.value(), where + "/" + item.key());
            if (!found.empty()) {
                return found;
            }
        }
    } else if (j.is_array()) {
        for (std::size_t i = 0; i < j.size(); ++i) {
            const std::string found = firstNonFinite(j[i], where + "/" + std::to_string(i));
            if (!found.empty()) {
                return found;
            }
        }
    }
    return std::string();
}

/// @p c as an ASCII lower-case letter where it is an upper-case one (a mode's name is ASCII).
char lowerAscii(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

} // namespace

std::string projectShadeModeName(int row) {
    return row >= 0 && row < kShadeModeCount ? std::string(kShadeModes[row].name) : std::string();
}

int projectShadeModeRow(const std::string& name) {
    // (A row renamed in scene/shademode.h keeps its old name HERE, as a second spelling of its
    // row: `if (same(name, "<the old name>")) return <the row by its new name>;` before the walk.)
    for (int row = 0; row < kShadeModeCount; ++row) {
        const char* known = kShadeModes[row].name;
        std::size_t i = 0;
        while (i < name.size() && known[i] != '\0' && lowerAscii(name[i]) == lowerAscii(known[i])) {
            ++i;
        }
        if (i == name.size() && known[i] == '\0' && i > 0) {
            return row;
        }
    }
    return -1;
}

/// The Materials tab's per-zone edits as the file writes them (readMaterials reads them): each
/// zone's whole value set and its texture slots, with its key.
json materialsToJson(const std::vector<ProjectMaterial>& materials) {
    json out = json::array();
    for (const ProjectMaterial& m : materials) {
        json mat = materialToJson(m.params, m.textures);
        mat["zone"] = m.zone;
        out.push_back(std::move(mat));
    }
    return out;
}

bool writeProjectFile(const std::string& path, const ProjectDocument& doc, std::string* reason) {
    if (reason != nullptr) {
        reason->clear();
    }
    json root;
    root["format"]  = kFormatMarker;
    root["version"] = kVersion;

    json figures = json::array();
    for (const ProjectFigure& fig : doc.figures) {
        json entry;
        entry["source"] = fig.source;
        if (!fig.name.empty()) {
            entry["name"] = fig.name;
        }
        if (fig.outlined) {
            entry["outline"] = outlineToJson(fig.outline);
        }
        if (!fig.attachments.empty()) { // (written only where there are any)
            json attachments = json::array();
            for (const ProjectAttachment& attachment : fig.attachments) {
                json object = {{"source", attachment.source}};
                if (!attachment.name.empty()) {
                    object["name"] = attachment.name;
                }
                if (attachment.outlined) {
                    object["outline"] = outlineToJson(attachment.outline);
                }
                if (!attachment.materials.empty()) {
                    object["materials"] = materialsToJson(attachment.materials);
                }
                attachments.push_back(std::move(object));
            }
            entry["attachments"] = std::move(attachments);
        }

        json pose = json::array();
        for (const auto& [name, value] : fig.pose) {
            pose.push_back(json::array({name, value.x, value.y, value.z}));
        }
        entry["pose"] = std::move(pose);

        json pins = json::array();
        for (const std::string& name : fig.pins) {
            pins.push_back(name);
        }
        entry["pins"] = std::move(pins);

        if (!fig.joinedPins.empty()) { // (written only where there are any: most figures have none)
            json joined = json::array();
            for (const ProjectJoinedPin& pin : fig.joinedPins) {
                // (A pin nobody adjusted is the plain pair it always was; an object only where a
                // pin point was moved off its joint.)
                if (pin.pointBoneA.empty() && pin.pointBoneB.empty()) {
                    joined.push_back(json::array({pin.a, pin.b}));
                    continue;
                }
                json object = {{"joints", json::array({pin.a, pin.b})}};
                if (!pin.pointBoneA.empty()) {
                    object["pointA"] = {{"bone", pin.pointBoneA},
                                        {"offset", json::array({pin.pointOffsetA.x, pin.pointOffsetA.y, pin.pointOffsetA.z})}};
                }
                if (!pin.pointBoneB.empty()) {
                    object["pointB"] = {{"bone", pin.pointBoneB},
                                        {"offset", json::array({pin.pointOffsetB.x, pin.pointOffsetB.y, pin.pointOffsetB.z})}};
                }
                joined.push_back(std::move(object));
            }
            entry["joinedPins"] = std::move(joined);
        }

        entry["rootBone"] = fig.rootBone;
        entry["rootTranslation"] = json::array({fig.rootTranslation.x, fig.rootTranslation.y,
                                                fig.rootTranslation.z});
        entry["transform"] = {
            {"translation", json::array({fig.translation.x, fig.translation.y, fig.translation.z})},
            {"rotation",    json::array({fig.rotation.x, fig.rotation.y, fig.rotation.z, fig.rotation.w})},
            {"scale",       json::array({fig.scale.x, fig.scale.y, fig.scale.z})},
        };
        if (!fig.materials.empty()) {
            entry["materials"] = materialsToJson(fig.materials);
        }
        figures.push_back(std::move(entry));
    }
    root["figures"] = std::move(figures);

    // The Scene panel's collections (written only where the document names any).
    if (!doc.collections.empty()) {
        json collections = json::array();
        for (const OutlineCollection& collection : doc.collections) {
            collections.push_back({
                {"id", collection.id},
                {"name", collection.name},
                {"order", collection.order},
                {"hiddenViewport", collection.hiddenViewport},
                {"hiddenRender", collection.hiddenRender},
                {"unselectable", collection.unselectable},
            });
        }
        root["collections"] = std::move(collections);
    }

    // The environment: the panorama's path and every lighting dial by its key (the settings'
    // own tables, lightingsettings.h — the order of keys in the file is the serializer's,
    // alphabetical, whatever order they are set in).
    const LightingSettings& s = doc.environment.settings;
    json settings = json::object();
    for (const LightingFloat& dial : kLightingFloats) {
        settings[dial.key] = s.*dial.member;
    }
    for (const LightingSwitch& dial : kLightingSwitches) {
        settings[dial.key] = s.*dial.member;
    }
    for (const LightingChoice& dial : kLightingChoices) {
        settings[dial.key] = s.*dial.member;
    }
    root["environment"] = {
        {"hdri", doc.environment.hdri},
        {"settings", std::move(settings)},
    };
    if (!doc.environment.backdropImage.empty()) {
        root["environment"]["backdropImage"] = doc.environment.backdropImage;
    }

    // The light objects (scenelight.h): every field by name.
    json lights = json::array();
    for (const SceneLight& light : doc.lights) {
        lights.push_back({
            {"name", light.name},
            {"kind", lightKindKey(light.kind)},
            {"enabled", light.enabled},
            {"position", json::array({light.position.x, light.position.y, light.position.z})},
            {"turnDeg", light.turnDeg},
            {"tiltDeg", light.tiltDeg},
            {"temperature", light.temperatureK},
            {"color", json::array({light.color.x, light.color.y, light.color.z})},
            {"intensity", light.intensity},
            {"radius", light.radius},
            {"coneDeg", light.coneDeg},
            {"blend", light.blend},
            {"width", light.width},
            {"height", light.height},
            {"sunAngleDeg", light.sunAngleDeg},
            {"castShadow", light.castShadow},
            {"outline", outlineToJson(light.outline)},
        });
    }
    root["lights"] = std::move(lights);

    // The cartoon renderer's settings: every value by its key.
    json cartoon = json::object();
    for (const ToonField& field : kToonFields) {
        cartoon[field.key] = doc.toon.*field.member;
    }
    for (const ToonColor& color : kToonColors) {
        const glm::vec3& c = doc.toon.*color.member;
        cartoon[color.key] = json::array({c.x, c.y, c.z});
    }
    cartoon["pattern"] = doc.toon.pattern;
    cartoon["lines"] = doc.toon.lines;
    cartoon["paperBackground"] = doc.toon.paperBackground;
    cartoon["irisCustom"] = doc.toon.irisCustom;
    root["cartoon"] = std::move(cartoon);

    // The post processing (color, grading, lens effects, bloom, enhancement, film grain): every
    // value by its key, the colors as arrays, the LUT by its file's path where one is chosen.
    json postProcessing = json::object();
    for (const PostField& field : kPostFields) {
        postProcessing[field.key] = doc.post.*field.member;
    }
    for (const PostColor& color : kPostColors) {
        const glm::vec3& c = doc.post.*color.member;
        postProcessing[color.key] = json::array({c.x, c.y, c.z});
    }
    postProcessing[kPostColoredGrainKey] = doc.post.coloredGrain;
    if (!doc.post.lutPath.empty()) {
        postProcessing[kPostLutKey] = doc.post.lutPath;
    }
    root["postProcessing"] = std::move(postProcessing);

    const ProjectCamera& cam = doc.camera;
    root["camera"] = {
        {"target",   json::array({cam.target.x, cam.target.y, cam.target.z})},
        {"yaw",      cam.yaw},
        {"pitch",    cam.pitch},
        {"distance", cam.distance},
        {"ortho",    cam.ortho},
    };

    // The scene cameras (scenecamera.h): every field by name. (Written only where there are
    // any: a scene without one saves as it always did.)
    if (!doc.cameras.empty()) {
        json cameras = json::array();
        for (const SceneCamera& camera : doc.cameras) {
            cameras.push_back({
                {"name", camera.name},
                {"position", json::array({camera.position.x, camera.position.y, camera.position.z})},
                {"turnDeg", camera.turnDeg},
                {"tiltDeg", camera.tiltDeg},
                {"rollDeg", camera.rollDeg},
                {"keepAimed", camera.keepAimed},
                {"aimModel", camera.aimModel},
                {"aimJoint", camera.aimJoint},
                {"aimPoint", json::array({camera.aimPoint.x, camera.aimPoint.y, camera.aimPoint.z})},
                {"focalLengthMm", camera.focalLengthMm},
                {"sensorWidthMm", camera.sensorWidthMm},
                {"shiftX", camera.shiftX},
                {"shiftY", camera.shiftY},
                {"clipNear", camera.clipNear},
                {"clipFar", camera.clipFar},
                {"depthOfField", camera.depthOfField},
                {"fStop", camera.fStop},
                {"focusDistance", camera.focusDistance},
                {"blades", camera.blades},
                {"bladeRotationDeg", camera.bladeRotationDeg},
                {"anamorphic", camera.anamorphic},
                {"exposureMode", kCameraExposureKeys[static_cast<int>(camera.exposureMode)]},
                {"shutterSpeed", camera.shutterSpeed},
                {"iso", camera.iso},
                {"exposureCompensation", camera.exposureCompensation},
                {"projection", kCameraProjectionKeys[static_cast<int>(camera.projection)]},
                {"bladeCurvature", camera.bladeCurvature},
                {"temperatureK", camera.temperatureK},
                {"tint", camera.tint},
                {"headlampMode", kHeadlampModeKeys[static_cast<int>(camera.headlampMode)]},
                {"headlampTemperature", camera.headlampTemperatureK},
                {"headlampColor", json::array({camera.headlampColor.x, camera.headlampColor.y, camera.headlampColor.z})},
                {"headlampIntensity", camera.headlampIntensity},
                {"headlampSpecular", camera.headlampSpecular},
                {"headlampShadow", camera.headlampShadow},
                {"headlampCel", camera.headlampCel},
                {"outline", outlineToJson(camera.outline)},
            });
        }
        root["cameras"] = std::move(cameras);
    }

    // The views: which one was looked through, and where each stood.
    if (doc.views.present) {
        json views = json::object();
        views["current"] = doc.views.current;
        if (doc.views.camera >= 0) {
            views["camera"] = doc.views.camera;
        }
        for (int slot = 0; slot < kProjectViewCount; ++slot) {
            const ProjectViewFraming& framing = doc.views.framings[static_cast<std::size_t>(slot)];
            if (!framing.present) {
                continue;
            }
            views[kProjectViewKeys[slot]] = {
                {"target",   json::array({framing.target.x, framing.target.y, framing.target.z})},
                {"yaw",      framing.yaw},
                {"pitch",    framing.pitch},
                {"distance", framing.distance},
                {"roll",     framing.roll},
            };
        }
        root["views"] = std::move(views);
    }

    // The view: the shade mode BY NAME (ProjectView). A document that names none writes no
    // `view` at all — which is what a file from before the key reads as.
    if (!doc.view.shadeMode.empty()) {
        root["view"] = {{"shadeMode", doc.view.shadeMode}};
    }

    // A NUMBER THAT IS NOT FINITE is written as `null`, which the reader refuses — with the
    // whole file: the save would report success and the project could never be opened again.
    // Such a document is not written (the file that was there stays), and the log says where
    // the number is.
    if (const std::string bad = firstNonFinite(root, std::string()); !bad.empty()) {
        std::fprintf(stderr, "[project] not saved: the value at %s is not a finite number\n", bad.c_str());
        if (reason != nullptr) {
            *reason = "the value at " + bad + " is not a finite number";
        }
        return false;
    }

    // The text is made BEFORE any file is touched, and the file is then replaced in ONE step by
    // the whole text or left as it was (textfile.h): a stream opened on the file itself empties
    // it first, and its state read before the flush called a save to a full disk a success — an
    // empty file where the last good project was. A name that is not valid UTF-8 (a zone or a
    // bone named by a model file in another encoding) is written with the replacement character
    // in the bad bytes' place — the strict default THROWS on one, which left an empty file
    // behind and took the application down with it.
    std::string text;
    try {
        text = root.dump(2, ' ', false, json::error_handler_t::replace);
    } catch (const json::exception& e) {
        if (reason != nullptr) {
            *reason = std::string("the document could not be written as text (") + e.what() + ")";
        }
        return false;
    }
    text += '\n';
    return writeTextFileSafely(path, text);
}

bool readProjectFile(const std::string& path, ProjectDocument& doc, std::string& error) {
    doc = ProjectDocument{};

    std::ifstream in(utf8Path(path));
    if (!in) {
        // (Not there, or there and not ours to read — in use by another program, no permission:
        // two different things to a user looking for the file.)
        std::error_code ec;
        const bool      there = std::filesystem::exists(utf8Path(path), ec) && !ec;
        error = (there ? "the file could not be opened (is it in use, or not readable?): " : "file not found: ") + path;
        return false;
    }
    json root;
    try {
        in >> root;
    } catch (const json::exception& e) {
        error = std::string("not valid JSON: ") + e.what();
        return false;
    }
    if (!root.is_object()) {
        error = "not a project document (top level is not an object)";
        return false;
    }

    const auto formatIt = root.find("format");
    if (formatIt == root.end() || !formatIt->is_string() ||
        formatIt->get<std::string>() != kFormatMarker) {
        error = "not a PoseStudio project file (missing or wrong \"format\" marker)";
        return false;
    }
    const auto versionIt = root.find("version");
    if (versionIt == root.end() || !versionIt->is_number_integer() ||
        versionIt->get<int>() > kVersion) {
        error = "unsupported project file version (this build reads up to " +
                std::to_string(kVersion) + ")";
        return false;
    }

    // (Read into a document of its own and handed over whole: a failure half way leaves @p doc
    // empty, as the header says, never holding the figures that came before the bad one.)
    ProjectDocument read;
    const auto      figuresIt = root.find("figures");
    if (figuresIt != root.end()) {
        if (!figuresIt->is_array()) {
            error = "malformed document: \"figures\" is not an array";
            return false;
        }
        // (Each failure names its entry — "malformed figure entry 3 of 12 (C:/…/hero.duf): pose
        // row 7 is not …" — so a file edited by hand can be put right.)
        std::string at;
        for (const json& entry : *figuresIt) {
            ProjectFigure fig;
            if (!readFigure(entry, fig, at)) {
                error = "malformed figure entry " + std::to_string(read.figures.size() + 1) + " of " +
                        std::to_string(figuresIt->size()) + (fig.source.empty() ? std::string() : " (" + fig.source + ")") + ": " + at;
                return false;
            }
            read.figures.push_back(std::move(fig));
        }
    }

    std::string at;
    const auto  collectionsIt = root.find("collections");
    if (collectionsIt != root.end()) {
        if (!collectionsIt->is_array()) {
            error = "malformed document: \"collections\" is not an array";
            return false;
        }
        for (const json& entry : *collectionsIt) {
            OutlineCollection collection;
            collection.id = -1; // (an entry that names no id is no collection: dropped below)
            if (!readCollection(entry, collection, at)) {
                error = "malformed collection entry " + std::to_string(read.collections.size() + 1) + " of " +
                        std::to_string(collectionsIt->size()) +
                        (collection.name.empty() ? std::string() : " (" + inQuotes(collection.name) + ")") + ": " + at;
                return false;
            }
            read.collections.push_back(std::move(collection));
        }
        if (!read.collections.empty()) {
            sanitizeCollections(read.collections); // a first collection, sound parents, no id twice
        }
    }
    const auto  environmentIt = root.find("environment");
    if (environmentIt != root.end() && !readEnvironment(*environmentIt, read.environment, at)) {
        error = "malformed environment entry: " + at;
        return false;
    }
    const auto lightsIt = root.find("lights");
    if (lightsIt != root.end()) {
        if (!lightsIt->is_array()) {
            error = "malformed document: \"lights\" is not an array";
            return false;
        }
        for (const json& entry : *lightsIt) {
            SceneLight light;
            if (!readLight(entry, light, at)) {
                error = "malformed light entry " + std::to_string(read.lights.size() + 1) + " of " + std::to_string(lightsIt->size()) +
                        (light.name.empty() ? std::string() : " (" + inQuotes(light.name) + ")") + ": " + at;
                return false;
            }
            read.lights.push_back(std::move(light));
        }
    }
    const auto cameraIt = root.find("camera");
    if (cameraIt != root.end() && !readCamera(*cameraIt, read.camera, at)) {
        error = "malformed camera entry: " + at;
        return false;
    }
    const auto camerasIt = root.find("cameras");
    if (camerasIt != root.end()) {
        if (!camerasIt->is_array()) {
            error = "malformed document: \"cameras\" is not an array";
            return false;
        }
        for (const json& entry : *camerasIt) {
            SceneCamera camera;
            if (!readSceneCamera(entry, camera, at)) {
                error = "malformed camera entry " + std::to_string(read.cameras.size() + 1) + " of " + std::to_string(camerasIt->size()) +
                        (camera.name.empty() ? std::string() : " (" + inQuotes(camera.name) + ")") + ": " + at;
                return false;
            }
            read.cameras.push_back(std::move(camera));
        }
    }
    const auto viewsIt = root.find("views");
    if (viewsIt != root.end() && !readViews(*viewsIt, read.views, at)) {
        error = "malformed views entry: " + at;
        return false;
    }
    const auto cartoonIt = root.find("cartoon");
    if (cartoonIt != root.end() && !readToon(*cartoonIt, read.toon, at)) {
        error = "malformed cartoon entry: " + at;
        return false;
    }
    const auto postIt = root.find("postProcessing");
    if (postIt != root.end() && !readPost(*postIt, read.post, at)) {
        error = "malformed postProcessing entry: " + at;
        return false;
    }
    const auto viewIt = root.find("view");
    if (viewIt != root.end() && !readView(*viewIt, read.view, at)) {
        error = "malformed view entry: " + at;
        return false;
    }

    doc = std::move(read);
    return true;
}

} // namespace pose
