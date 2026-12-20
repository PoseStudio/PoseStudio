// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file rigconformer.h
 * @brief THE RIG STANDARD'S CONFORMER: gives a skeleton that authors no frames and no limits — a
 *        character read from an FBX file — the frames, rotation orders and limits of the standard,
 *        by the ROLE of each bone (rigroles.h), so that the posing engine poses it as it poses the
 *        reference figures.
 *
 * The engine's model of a joint is the reference generation's: a bone's pose channels act in an
 * ORIENTATION FRAME whose first-applied axis lies along the bone (the twist), the other two across
 * it (the bends), and the authored LIMITS say what the joint does — a knee is a fold because its
 * range is 166 degrees on one side, a twist helper is one because two of its channels are locked.
 * A rig from another tool has none of that: its local frames are its authoring tool's (a bone's
 * length along X in one, Y in another), and it carries no limits at all. The conformer:
 *   1. builds a PROVISIONAL armature of the raw skeleton — every frame aligned to its bone, the
 *      twist helpers (named so) locked across — so that the rig standard's inference can read its
 *      structure, and reads the ROLE of every bone;
 *   2. gives each bone the standard's frame for its role (the reference generation's convention:
 *      the trunk and the legs along Y, the arms and the hands along X, the feet along Z — the
 *      least rotation that takes that world axis onto the bone, the right side mirrored), its
 *      rotation order, and its limits (the reference generation's anatomical ranges per role,
 *      the right side mirrored; a twist helper's two cross channels locked; a segment whose rig has
 *      no twist helper keeps the twist on the bone itself);
 *   3. gives the rig's helper bones their DRIVERS (ModelBone::drivenBy): a share bone at a knee or
 *      an elbow takes half of that joint's rotation, a leaf twist helper the share of its
 *      segment's twist that its place along the segment says;
 *   4. gives every bone the standard names its NAME (RigRoles::standardName) — the face rig, the
 *      helpers and the unplaced keep the file's — so a pose saved on one conformed character
 *      loads on any other.
 * The mesh is untouched: the bind stays translation-only, so the figure renders exactly as read;
 * only what the pose channels MEAN changes.
 *
 * WHERE IT BELONGS IN THE BUILD: this is the one file of scene/ik that is NOT in the `posestudio_ik`
 * library (std + GLM only, shared with the IK harness). It is Qt-free, but it reads and writes the
 * importers' IR — `ModelData`, through `import/modeldata.h` (plain data: std + GLM, no Vulkan
 * header since the Vertex's Vulkan layout moved to scene/vertexlayout.h) — and it builds a
 * provisional `Armature` (`scene/armature.h`). The importers' folder is not on the library's
 * include path, so it is compiled with the APPLICATION (the root CMakeLists.txt lists it there). It
 * lives here because what it applies is the rig standard (rigroles.h); its one caller is the
 * rigged import (viewport/riggedimportservice.cpp), and a conformer change is checked by
 * re-importing a file, not by the harness on an existing skeleton dump (a dump carries its result).
 */

#ifndef RIGCONFORMER_H
#define RIGCONFORMER_H

#include "modeldata.h"

#include <string>
#include <vector>

namespace pose {

/// What the conformer found: the report of the rig standard's roles on this skeleton.
struct RigConformReport {
    bool                     conformed = false; ///< Frames and limits were written (false: no skeleton, or no rig could be built).
    bool                     complete = false;  ///< Every required role was found.
    int                      bones = 0;
    int                      bodyBones = 0;     ///< Bones under the hips.
    int                      twistHelpers = 0;
    int                      fingerJoints = 0;
    int                      toeJoints = 0;
    int                      unplaced = 0;      ///< Bones of the body the standard has no role for.
    int                      drivenHelpers = 0; ///< Helper bones given a driver (half a joint's bend, a share of a segment's twist).
    int                      renamed = 0;       ///< Bones given the standard's name (the face rig and the helpers keep their file's).
    std::vector<std::string> collisions;        ///< Standard names NOT applied, each with why: two bones would carry it, or a kept name does.
    int                      spineLinks = 0;
    int                      neckLinks = 0;
    std::vector<std::string> missing;           ///< The required roles not found.
    std::vector<std::string> overridden;        ///< Bones whose role the FILE gave (a VRM humanoid map) against the structural reading, each with both readings.
    std::string              roles;             ///< The full conformance report (RigRoles::report).
};

/// Conforms @p data's skeleton to the rig standard (see the file comment), in place. A model with
/// no bones is left alone. The body mesh sample for the inference is taken from @p data's meshes.
RigConformReport conformRigToStandard(ModelData& data);

} // namespace pose

#endif // RIGCONFORMER_H
