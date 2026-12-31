// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file jointtransform.h
 * @brief What the Properties tab's joint page shows for the selected joint: its name and its three dials.
 *
 * A plain-data contract between the scene and the properties panel (like LightingSettings): the
 * scene fills one from the active figure's selected joint (Scene::selectedJointTransform), the
 * viewport hands it out, the panel mirrors it into its rows. The dials themselves — which channel
 * each turns, its scale and its range — are the armature's (Armature::jointDial).
 */

#ifndef JOINTTRANSFORM_H
#define JOINTTRANSFORM_H

#include <string>

namespace pose {

struct JointTransform {
    /// One row: a dial on the 0-100 scale of its joint's limit (see JointDial). `enabled` is
    /// false for a motion the joint does not have (a locked channel).
    struct Dial {
        bool  enabled = false;
        float value = 0.0f;
        float minValue = 0.0f;
        float maxValue = 0.0f;
        bool operator==(const Dial& o) const {
            return enabled == o.enabled && value == o.value && minValue == o.minValue && maxValue == o.maxValue;
        }
    };

    /// THE FIGURE (2026-11-05; the user: "we have to be able to easily position the character (up
    /// down left right) and twist the entire character"): where the active figure stands and which
    /// way she faces — the rig root's pose translation in centimetres (world axes: x her left,
    /// y up, z the way an unturned figure faces) and its rotation as three angles in degrees: a
    /// TURN about the vertical (0 = facing +z as imported, positive = toward her left), then a TIP
    /// about her own lateral axis (positive = forward, face down), then a TILT about her own
    /// forward axis (positive = toward her left). All of it is POSE: a pose file and a project
    /// carry it, Reset Pose takes it back, undo steps over it.
    /// A STATIC model selected instead (an OBJ, a Gaussian splat scene, a primitive, a null)
    /// shows the same rows off its MODEL TRANSFORM — plus Scale per axis, in percent of the size
    /// it was imported at (since 2026-12-30: one Scale until then) — with isStatic set; those
    /// edits are not pose edits (no undo entry, not a pose file's), though a project carries the
    /// transform. (The Properties tab shows these rows as its Transform group.)
    struct Figure {
        bool  valid = false; ///< A posable figure is active (a joint need not be selected), or a static model is selected.
        float x = 0.0f, y = 0.0f, z = 0.0f; ///< cm
        float turnDeg = 0.0f, tipDeg = 0.0f, tiltDeg = 0.0f;
        float scalePct[3] = {100.0f, 100.0f, 100.0f}; ///< A static model's scale along its own X, Y, Z (100 = as imported); a figure's Scale, one value, in all three.
        bool  isStatic = false;  ///< The rows read and set a static model's transform.
        bool  isNull = false;    ///< The static model is a NULL (a transform and nothing in it: no Dimensions).
        bool  operator==(const Figure& o) const {
            return valid == o.valid && x == o.x && y == o.y && z == o.z && turnDeg == o.turnDeg && tipDeg == o.tipDeg &&
                   tiltDeg == o.tiltDeg && scalePct[0] == o.scalePct[0] && scalePct[1] == o.scalePct[1] &&
                   scalePct[2] == o.scalePct[2] && isStatic == o.isStatic && isNull == o.isNull;
        }
    };

    bool        valid = false; ///< A joint is selected on the posable figure.
    std::string name;          ///< The joint's name (the bend bone's, for a selected twist bone).
    int         groupCount = 0; ///< The OTHER joints of a Shift+click selection the dials turn with it (each by the same change).
    Dial        dials[3];      ///< Indexed by JointDialKind: BendForward, BendSideways, Twist (the tab labels them Bend, Side-Side, Twist).
    Figure      figure;        ///< The active figure's place and orientation, valid with any posable figure.

    bool operator==(const JointTransform& o) const {
        return valid == o.valid && name == o.name && groupCount == o.groupCount && dials[0] == o.dials[0] && dials[1] == o.dials[1] &&
               dials[2] == o.dials[2] && figure == o.figure;
    }
    bool operator!=(const JointTransform& o) const { return !(*this == o); }
};

/// THE DIMENSIONS GROUP of the Properties tab (2026-12-30; the user: "a new group for Dimensions
/// … Height, Width, Length … a fourth dimension that is not editable for how tall the figure is
/// when standing"): how big the selected object is, in METRES, by axis — X its width, Y its
/// height, Z its length. Read on demand (Scene::selectedDimensions), not with the dials: a
/// figure's are measured off her posed skin, a skin pass.
/// - A STATIC model (an OBJ, a primitive, a splat scene): its imported box times its scale, along
///   its OWN axes (so a turn changes nothing), editable: a size set is its scale on that axis.
/// - A FIGURE: the extent of her posed body (her hair left out) along HER axes — her lateral, the
///   vertical, the way she faces (her Turn alone: a figure lying down is as "tall" as she is
///   thick) — read-only, since she cannot be scaled; and her STANDING HEIGHT, her bind pose's
///   height, whatever the pose (Model::standingHeight).
/// - A null, a fitted hair, a light, a camera, nothing: invalid.
struct ObjectDimensions {
    bool  valid = false;
    float size[3] = {0.0f, 0.0f, 0.0f}; ///< metres: X (width), Y (height), Z (length)
    bool  editable = false;             ///< A static model's: a size set changes its scale on that axis.
    bool  hasStanding = false;          ///< A figure's: standingHeight is hers.
    float standingHeight = 0.0f;        ///< metres
    bool  operator==(const ObjectDimensions& o) const {
        return valid == o.valid && size[0] == o.size[0] && size[1] == o.size[1] && size[2] == o.size[2] &&
               editable == o.editable && hasStanding == o.hasStanding && standingHeight == o.standingHeight;
    }
    bool operator!=(const ObjectDimensions& o) const { return !(*this == o); }
};

} // namespace pose

#endif // JOINTTRANSFORM_H
