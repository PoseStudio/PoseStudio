// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file riggedimport.h
 * @brief What the rigged-character readers share — the FBX (import/fbx/), glTF (import/gltf/) and
 *        USD (import/usd/) readers each turn one file into a ModelData with the skinned meshes,
 *        their materials and textures, and a RAW skeleton (names, hierarchy, bind positions;
 *        identity frames, no limits) that the rig standard's conformer (scene/ik/rigconformer.h)
 *        then gives the frames, rotation orders and limits of each bone's role.
 *
 * The readers differ in how they read a file; what they settle afterwards is the same, and lives
 * here so the three cannot drift: the figure FACING +z with her left at +x (the yaw read off the
 * skeleton and baked into geometry and bones), centred over the origin, standing on the floor
 * (the lowest vertex at y = 0), the bones written out with unique names (finishRiggedModel); the
 * unit rule and the skinning mode of the formats that share one (rescaleCentimetreRig,
 * finishLinearSkinning); and the import summary every service logs (RiggedImportInfo). What the
 * readers share WHILE they read a skeleton and its skin is riggedskeleton.h. What is not about
 * rigs lives beside the IR: the search for a texture file a model refers to
 * (import/texturefinder.h), normals for a mesh that came without them (import/meshrepair.h), the
 * material helpers (import/materialfill.h). Qt-free (std + GLM).
 */

#ifndef RIGGEDIMPORT_H
#define RIGGEDIMPORT_H

#include "modeldata.h"
#include "texturefinder.h"

#include <string>
#include <utility>
#include <vector>

namespace pose {

/// What a reader found and did — for the import log. One struct for every format; a field a
/// format has no reading for stays at its default.
/// (The texture counters `externalTextures` / `missingTextures` and the `notes` — anything worth a
/// line in the log — are the base's: the texture finder writes them, texturefinder.h.)
struct RiggedImportInfo : TextureSearchReport {
    std::string              sourceAxes;          ///< The file's own axes and unit, as text.
    std::string              skinningMethod;      ///< "linear" / "dual quaternion" / "rigid" / "none".
    float                    heightMetres = 0.0f; ///< The skeleton's (or the mesh's) height after conversion.
    float                    yawDegrees = 0.0f;   ///< The turn applied so the figure faces +z.
    float                    groundedMm = 0.0f;   ///< How far the figure was moved onto the floor.
    int                      bones = 0;
    int                      prunedLeaves = 0;    ///< Skinless leaf bones left out (an exporter's end markers).
    int                      skinnedMeshes = 0;
    int                      rigidMeshes = 0;
    int                      materials = 0;
    int                      embeddedTextures = 0; ///< Textures that came as bytes inside the model file.
    /// The bones a file's humanoid map names (a VRM avatar's): the bone's index and the rig
    /// standard's name for its role. For the LOG alone — the service prints how many there were.
    /// What the rig's role inference takes as given is each bone's own ModelBone::roleHint, which
    /// the reader sets from the same map (RawSkeletonBone::roleHint).
    std::vector<std::pair<int, std::string>> roleHints;
    std::string              avatar;              ///< "VRM 1.0" / "VRM 0.x" and the avatar's title, for a VRM file; empty otherwise.
};

/// One bone as a reader found it: its name as the file has it (made unique on output), its parent
/// in the list (parents come BEFORE their children), its bind position in the world the reader
/// settled (metres, Y up), and, when the file said so, where its tip lies (an end marker the reader
/// left out of the skeleton — the direction of a bone with no joint below it).
struct RawSkeletonBone {
    std::string name;
    int         parent = -1;
    glm::vec3   position{0.0f};
    glm::vec3   tip{0.0f};
    bool        hasTip = false;
    std::string roleHint; ///< ModelBone::roleHint: what the file says the bone is, if it says.
};

/// UNITS, BY THE SKELETON'S HEIGHT — for a format that is metres by definition (glTF) or whose
/// stated unit can miss a scale the skeleton layer does not carry (USD): a skeleton of three
/// bones or more that stands OVER 20 m tall was written in centimetres, and bones, tips and
/// vertices are brought down by a hundred, with a note in @p info. Returns whether it rescaled.
/// Never applied to a boneless (static) model: a large scene is as large as it is. Soft spots,
/// recorded: a rigged thing that really is over 20 m tall (a creature, a crane) comes in a
/// hundredth of its size, and a rig written in millimetres is still a hundred times too tall.
bool rescaleCentimetreRig(ModelData& model, std::vector<RawSkeletonBone>& bones, RiggedImportInfo* info);

/// The shared last step of every rigged-character reader. Turns the figure to face +z (the yaw
/// read off the bones: the lateral axis is the skeleton's widest horizontal spread, the toes give
/// the sign), centres it over the hips (the first bone with two children or more; the mesh's
/// centroid for a boneless model), puts its lowest vertex on y = 0, and writes @p model's bones
/// from @p bones — raw: translation-only binds, identity frames, "XYZ", no limits, unique names.
/// Fills @p info's bones, height, yaw and grounding, and notes an unusual height for a figure (a
/// model with a skeleton).
///
/// THE CONTRACT: @p model holds at least one mesh with a vertex (every reader refuses a file with
/// no mesh before it calls this: the floor shift is measured over the vertices). It first takes
/// out the vertices whose position is not a number, with their triangles (meshrepair.h), and
/// THROWS std::runtime_error when none is left, or when a JOINT stands at a position that is not
/// a number (a joint cannot be left out of a skeleton); a tip that is not a number is dropped.
void finishRiggedModel(ModelData& model, std::vector<RawSkeletonBone>& bones, RiggedImportInfo* info);

/// The skinning mode of a format whose skins are LINEAR blend skinning by definition (glTF,
/// UsdSkel): with any skinned mesh, every mesh of the model is blended linearly in the viewport
/// (MeshData::linearSkinning — a per-model choice; the native figures stay dual quaternion), and
/// @p info says "linear" / "rigid" (a skeleton, nothing skinned to it) / "none". After
/// finishRiggedModel. (The FBX reader reads the mode off the file and has its own tail.)
void finishLinearSkinning(ModelData& model, RiggedImportInfo* info, bool anySkinned, int boneCount);

} // namespace pose

#endif // RIGGEDIMPORT_H
