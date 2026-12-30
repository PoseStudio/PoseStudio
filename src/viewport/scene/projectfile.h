// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file projectfile.h
 * @brief The `.pss` project file: the whole working scene — figures with their poses, model
 *        transforms, the lighting environment, the camera framing and the shade mode it was
 *        looked at in — written out and read back.
 *
 * A project file is a small (kilobyte-scale) versioned JSON document that REFERENCES every
 * imported model by its source path — a figure (`.duf`/`.dsf`), a rigged character (FBX, glTF,
 * VRM, USD), a static model (`.obj`), a Gaussian splat scene — instead of duplicating its
 * geometry or textures: loading re-imports each one from its source and restores the saved
 * state on top. (The entries are called "figures" in the file and in the types below for the
 * format's first use; an entry is any model.)
 * The document carries an explicit format marker ("posestudio.project") and version; unknown
 * FIELDS are ignored (forward compatibility), a higher/unknown VERSION is rejected (we don't
 * guess). This file owns the codec only — it never touches a figure — and is Qt-free (<fstream> +
 * nlohmann alone), so the Scene's save/load are thin forwarders and the format has exactly one
 * reader and one writer, mirroring posefile.h's discipline: a bad file is rejected WHOLE, never
 * half-applied — and a save replaces the file in one step, whole or not at all (textfile.h).
 * Paths are UTF-8. Its guard is tools/projectfile (CTest `project-file-check`).
 */

#ifndef PROJECTFILE_H
#define PROJECTFILE_H

#include "posefile.h"          // PoseRows (the figure's pose snapshot rows)
#include "lightingsettings.h"  // LightingSettings (the environment dials)
#include "toonsettings.h"      // ToonSettings (the cartoon renderer)
#include "postsettings.h"      // PostSettings (the post processing: lens effects, bloom, film grain)
#include "materialjson.h"      // ProjectTexture, and the material's JSON codec (shared with materialfile.h)
#include "materialparams.h"    // MaterialParams (the Materials tab's per-zone values)
#include "scenelight.h"        // SceneLight (the light objects)
#include "scenecamera.h"       // SceneCamera (the scene cameras)
#include "sceneoutline.h"      // OutlineCollection, OutlineSlot (the Scene panel's collections and places)

#include <glm/glm.hpp>

#include <array>
#include <string>
#include <utility>
#include <vector>

namespace pose {

/// One zone's material as the Materials tab left it (2026-11-09): the zone's key (its name, or
/// "#i" for an unnamed zone — Model::zoneKey), its whole value set, and the texture slots the
/// tab changed (ProjectTexture, materialjson.h): each slot's name and what it holds now — a file
/// path, or "" for a cleared slot. A slot not listed is the import's own.
struct ProjectMaterial {
    std::string                 zone;
    MaterialParams              params;
    std::vector<ProjectTexture> textures; ///< The slots that differ from the import (paths are absolute).
    /// The keys the file's zone object NAMED, as the file spells them ("zone", "roughness",
    /// "smoothByAngle", …) — filled by the reader, not read by the writer (which names every
    /// value). Only THOSE values of `params` are the file's. A value the file does not name —
    /// it was saved by a build that did not know the value yet: the smoothing, the transmission
    /// roughness — holds the struct's default in `params`, which is not what the zone should
    /// get: the re-imported zone keeps its own (Model::applyMaterialOverride takes this list;
    /// materialWithNamedValues is the rule).
    std::vector<std::string>    named;
    /// Whether `params` is the zone's WHOLE value set, every value meant: a capture made in
    /// memory (VulkanWindow::captureProjectFigure, for a hair fitted, taken off or undone), never
    /// a file read. Such a capture names nothing, and read as a file's — only the named values —
    /// it would give the re-imported zone its own imported values back: every edit lost. Not
    /// written, not read: the reader leaves it false.
    bool                        whole = false;
    /// WHICH of the zones with this key the override is (Model::MaterialOverride::occurrence), for
    /// a capture in memory; -1 for a file's — it does not say — every zone with the key. Not
    /// written, not read.
    int                         occurrence = -1;

    /// Whether the file named @p key.
    bool names(const char* key) const {
        for (const std::string& name : named) {
            if (name == key) {
                return true;
            }
        }
        return false;
    }
};

/// One saved JOINED PIN: the two joints pinned to each other, by bone name, and where each end
/// is attached — its PIN POINT: the bone that carries it ("" = the end is at its joint, where
/// every pin starts) and the point's offset from that bone's joint in the bone's frame (metres).
struct ProjectJoinedPin {
    std::string a;
    std::string b;
    std::string pointBoneA;
    std::string pointBoneB;
    glm::vec3   pointOffsetA{0.0f};
    glm::vec3   pointOffsetB{0.0f};
};

/// One piece ATTACHED to a figure (2026-12-18): a hair preset fitted onto her — an object of its
/// own in the scene, posed by her skeleton (Model::isAttached): the file it was fitted from, and
/// its Materials tab edits, which follow a figure's rules (ProjectFigure::materials).
struct ProjectAttachment {
    std::string                  source;    ///< Absolute path of the fitted file.
    /// The Scene panel's name for it (`name`; empty = named after its file) and whether it is
    /// shown (`outline`: its two switches; its place is its figure's). @c outlined says the
    /// file carried an outline (one from before the Scene panel carries none: shown).
    std::string                  name;
    OutlineSlot                  outline;
    bool                         outlined = false;
    std::vector<ProjectMaterial> materials; ///< Its zones' edits (`materials`; written only where there are any).
};

/// One saved figure: its source file plus the state to restore onto the re-imported model.
struct ProjectFigure {
    std::string          source;   ///< Absolute path of the imported file (any format the application imports).
    /// THE SCENE PANEL (sceneoutline.h): the name the object is listed under (`name`; empty =
    /// named after its file), and the collection it is filed in, its place there and its two
    /// visibility switches (`outline`). @c outlined says the file carried an outline — a
    /// project from before the Scene panel carries none, and its objects open in the first
    /// collection, in the file's order, shown.
    std::string          name;
    OutlineSlot          outline;
    bool                 outlined = false;
    /// What is ATTACHED to the figure — the hair fitted onto it (Model::attachments), in the order
    /// it was fitted, each fitted onto her again when the project is opened (`attachments`;
    /// written only where there are any, absent in every file from before 2026-12-18).
    std::vector<ProjectAttachment> attachments;
    PoseRows             pose;     ///< The pose snapshot's rotation rows: (bone name, Euler degrees).
    std::vector<std::string> pins; ///< The user's pinned bone names (the snapshot's @pin: rows).
    /// The JOINED PINS: joints pinned to each other (the snapshot's @join: rows), each with its
    /// two PIN POINTS where they were moved off their joints (the @join1: / @join2: rows).
    std::vector<ProjectJoinedPin> joinedPins;
    std::string          rootBone; ///< The bone carrying the saved pose translation ("" = none).
    glm::vec3            rootTranslation{0.0f}; ///< The skeleton root's pose translation (@trans: row).
    glm::vec3            translation{0.0f};     ///< The model transform's translation part.
    glm::vec4            rotation{0.0f, 0.0f, 0.0f, 1.0f}; ///< ...rotation part (a unit quaternion x,y,z,w).
    glm::vec3            scale{1.0f};           ///< ...scale part.
    /// The Materials tab's edits: every zone whose material differs from the imported one (the
    /// unchanged zones are not written — the re-imported file supplies them).
    std::vector<ProjectMaterial> materials;
};

/// The saved environment: the HDRI reference path plus all the live lighting dials.
struct ProjectEnvironment {
    std::string       hdri;  ///< The chosen panorama's path (empty = the procedural studio).
    LightingSettings  settings;
    /// The IMAGE BACKDROP's picture (`backdropImage`; scene/backdropimage.h): empty = none (and
    /// every project saved before 2026-12-11). Its mode and dials are `settings`' own
    /// (backdropMode 3, backdropImage*). Written only where there is one.
    std::string       backdropImage;
};

/// The saved camera framing (scene/camera.h's orbit state).
struct ProjectCamera {
    glm::vec3 target{0.0f, 0.9f, 0.0f}; ///< The orbit's aim point.
    float     yaw = 0.0f;               ///< Around the world up axis (radians).
    float     pitch = 0.0f;             ///< Above/below the horizon (radians).
    float     distance = 2.6f;          ///< Eye-to-target distance.
    bool      ortho = false;            ///< Orthographic projection (an axis view) or perspective.
};

/// HOW THE SCENE WAS LOOKED AT when it was saved (the file's `view` object) — what is no part of
/// the scene itself but belongs to the picture the user left: a scene set up as a cartoon is
/// opened as a cartoon. Today that is the viewport's SHADE MODE.
struct ProjectView {
    /// The shade mode, BY THE NAME of its row in the shading picker (scene/shademode.h:
    /// "PBR Shaded", "Cartoon Shaded", …) — never the row's index: rows have been inserted
    /// before, and an index would then name another mode. "" = the file names none (a project
    /// saved before there was the key, or a document made without it): THE SCENE THEN OPENS IN
    /// THE DEFAULT MODE (kDefaultShadeMode, PBR Shaded), as every project did before the key —
    /// and so does one that names a mode this build has no row for (projectShadeModeRow: a
    /// newer build's mode — the reader keeps the name as written; whoever opens the document
    /// shows the default and says so). Never the mode the viewport was in before the Open.
    std::string shadeMode;
};

/// The name a project stores the shade mode of picker row @p row by ("" for a row there is
/// none of), and the row a stored @p name means (-1: no row of this build has that name; ASCII
/// case is not told apart). The names are scene/shademode.h's, so a row that is ever RENAMED
/// must keep its old name here as a second spelling, or the projects saved under it forget
/// their mode (and open in the default one).
std::string projectShadeModeName(int row);
int         projectShadeModeRow(const std::string& name);

/// THE VIEWS (the file's `views` object): which view the viewport looked through when the
/// project was saved, and where each view that keeps a framing of its own stood — Perspective
/// and the six flat views, by the keys below (the viewport's own, viewpreset.h, in its order).
/// A file from before the views has none of it (present = false): it opens by its `camera`
/// object alone, as it always did.
inline constexpr int         kProjectViewCount = 7;
inline constexpr const char* kProjectViewKeys[kProjectViewCount] = {"perspective", "top", "bottom", "front", "back", "left", "right"};
struct ProjectViewFraming {
    bool      present = false;          ///< The file says where this view stood.
    glm::vec3 target{0.0f, 0.9f, 0.0f}; ///< The point it looks at.
    float     yaw = 0.0f;               ///< Radians, as ProjectCamera's.
    float     pitch = 0.0f;
    float     distance = 2.6f;
    float     roll = 0.0f;              ///< Radians, about the line of sight (a flat view turned on its own axis).
};
struct ProjectViews {
    bool        present = false;         ///< The file carried the object.
    std::string current = "perspective"; ///< A key of kProjectViewKeys, or "camera".
    int         camera = -1;             ///< With "camera": which of the document's cameras.
    std::array<ProjectViewFraming, kProjectViewCount> framings;
};

/// The whole `.pss` document: every figure in scene order, the environment, the light objects,
/// the scene cameras, the views, the cartoon settings and the view's shade mode.
struct ProjectDocument {
    std::vector<ProjectFigure>  figures; ///< In scene order — the Nth entry becomes the Nth figure.
    /// THE SCENE PANEL'S COLLECTIONS (sceneoutline.h; the file's `collections` array: id, name,
    /// order and the two visibility switches of each - collections are flat). Empty = the file names none (a
    /// project from before the Scene panel): the one first collection. What is read is made
    /// sound (sanitizeCollections): a first collection there is always.
    std::vector<OutlineCollection> collections;
    ProjectEnvironment          environment;
    std::vector<SceneLight>     lights;  ///< The light objects (scenelight.h), in the order they were added.
    /// THE FRAMING THE PICTURE WAS LEFT IN, as one orbit (target, angles, distance, projection):
    /// all a file from before the views says of the viewport, and still written — a build from
    /// before them opens a newer project looking where it was left.
    ProjectCamera               camera;
    /// THE SCENE CAMERAS (scenecamera.h; the file's `cameras` array), in the order they were added.
    std::vector<SceneCamera>    cameras;
    /// Which view was looked through and where each view stood (the file's `views` object).
    ProjectViews                views;
    /// THE CARTOON RENDERER's settings (toonsettings.h; the file's `cartoon` object: every value
    /// by its key, absent = the default — a project from before the renderer has none of it).
    ToonSettings                toon;
    /// THE POST PROCESSING (postsettings.h; the file's `postProcessing` object: every value by
    /// its key, absent = the default — a project from before it has none of it, and opens with
    /// the viewport's bloom as it always was and nothing else).
    PostSettings                post;
    /// How the scene was looked at: the shade mode (the file's `view` object; absent = nothing
    /// said, and the scene opens in the default mode).
    ProjectView                 view;
};

/// Writes @p doc to @p path (UTF-8) as versioned JSON (`"format": "posestudio.project"`,
/// `"version": 1`). Returns false if the file can't be written — and then the file that was
/// there is LEFT AS IT WAS: the document is saved in one step, whole or not at all (textfile.h).
/// False, too, for a document that holds a number which is not finite (a NaN in a pose, a
/// transform or a material): written, the reader would refuse the whole file; where the number
/// is goes to stderr, under `[project]` — and into @p reason (optional), which says why the
/// DOCUMENT was refused before any file was touched, and stays empty where it is the FILE that
/// could not be written (the folder, the drive: the caller knows the path).
bool writeProjectFile(const std::string& path, const ProjectDocument& doc, std::string* reason = nullptr);

/// Reads @p path (UTF-8) into @p doc (leaving it empty on failure). Returns false — with a
/// human-readable @p error that says WHERE: the entry's number and name, the value's key — if the
/// file can't be opened, is not valid JSON, carries a different format marker, a higher/unknown
/// version, or a malformed or non-finite value; unknown fields are ignored. Rotation rows are
/// wrapped into [-360, 360] as in posefile.h.
bool readProjectFile(const std::string& path, ProjectDocument& doc, std::string& error);

} // namespace pose

#endif // PROJECTFILE_H
