// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file primitives.h
 * @brief THE PRIMITIVES — the objects the Create menu makes with no file behind them: a cube, a
 *        wedge, a sphere, a cylinder, a cone, a torus, a capsule, a plane, and two cycloramas
 *        (a studio's seamless floor-into-wall backdrop, with one wall or two).
 *
 * WHAT ONE IS. A primitive is an ordinary static model — one mesh, one material — made by
 * makePrimitive() as the ModelData every importer hands over, so everything a model has applies to
 * it with no code of its own: the Materials tab, the Properties tab's place / turn / scale, the
 * Scene panel, a render. What tells it from an imported model is WHERE IT CAME FROM: its source is
 * not a file but the text `primitive:<key>` (primitiveSource), which a project writes as it writes
 * a file's path, and from which the project's reader makes the primitive again.
 *
 * THE SHAPES, all in metres, y up, STANDING ON THE FLOOR at the origin (y = 0 is their lowest
 * point), facing +z as an imported figure does:
 *   - Cube       1 x 1 x 1.
 *   - Wedge      a ramp 1 wide, 1 deep, 1 high: a right-angled triangular prism, its upright
 *                face at the back (-z), its slope falling toward the front.
 *   - Sphere     a UV sphere 1 across (64 segments round, 32 rings).
 *   - Cylinder   1 across, 1 high, capped.
 *   - Cone       1 across at its base, 1 high, capped.
 *   - Torus      lying flat: 1 across in all, its tube 0.25 thick.
 *   - Capsule    standing: 0.5 across, 1 high in all (a cylinder between two half spheres).
 *   - Plane      2 x 2, one face, facing up, kPrimitiveFloorLift over the floor.
 *   - Cyclorama  a floor 18 wide (x -9 .. 9) that runs 6 m toward the viewer from the origin
 *                and, 3 m behind it, curves up (a cove of 1.2 m radius) into a wall 6 m high;
 *                with TWO walls a second wall stands at the viewer's left (x = -4, the floor
 *                running on to x = 14), joined to the floor and to the back wall by coves of the
 *                same radius and to both at the corner by an eighth of a sphere. Its floor lies
 *                kPrimitiveFloorLift over the grid's plane, so that it — and not the floor grid
 *                under it — is what a shadow falls on. A studio's white (0.8), not the grey.
 *
 * WHAT EVERY SHAPE PROMISES (tools/primitives/check_primitives.cpp holds each to it): finite
 * positions; unit normals that point OUT of a closed shape (up from a plane, toward the room from
 * a cyclorama); triangles wound to agree with their normals (the mesh shader lights a face by the
 * side it is seen from, so a triangle wound the other way would be lit inside out); texture
 * coordinates within 0..1 with v running DOWN the image, as the engine's do; no triangle without
 * an area; and a closed shape closed (every edge shared by two triangles, by position).
 *
 * Qt-free: std + GLM + the import layer's plain model data.
 */

#ifndef PRIMITIVES_H
#define PRIMITIVES_H

#include "modeldata.h"

#include <string>

namespace pose {

/// The primitives, in the Create menu's order.
enum class PrimitiveKind { Cube, Wedge, Sphere, Cylinder, Cone, Torus, Capsule, Plane, Cyclorama1, Cyclorama2 };

inline constexpr int kPrimitiveKindCount = 10;

/// How far over the floor (y = 0) a primitive that IS a floor lies — a plane, a cyclorama — so
/// that the floor grid and its shadow stay under it, metres.
inline constexpr float kPrimitiveFloorLift = 0.002f;

/// The primitive's name as a new one is called in the scene ("Cube", "Sphere", "Cyclorama") —
/// English; the menu's own labels are the shell's.
const char* primitiveName(PrimitiveKind kind);

/// The word a project and a script name the kind by ("cube", "wedge", "sphere", "cylinder",
/// "cone", "torus", "capsule", "plane", "cyclorama1", "cyclorama2").
const char* primitiveKey(PrimitiveKind kind);

/// The kind @p key names (any case); false for a word that names none.
bool primitiveFromKey(const std::string& key, PrimitiveKind& kind);

/// WHERE A PRIMITIVE "CAME FROM", in place of a file's path: `primitive:<key>`.
std::string primitiveSource(PrimitiveKind kind);

/// The kind a source text names; false for anything else (a file's path).
bool primitiveFromSource(const std::string& source, PrimitiveKind& kind);

/// WHERE A NULL "CAME FROM": the text `null:` (a null is no primitive — it has no mesh at all —
/// but a project names it the same way).
inline constexpr const char* kNullSource = "null:";

/// Whether @p source names something PoseStudio makes itself — a primitive or a null — and not
/// a file to be found on disk.
bool isGeneratedSource(const std::string& source);

/// The primitive as a model: one mesh named after it, a plain matte material, no skeleton.
ModelData makePrimitive(PrimitiveKind kind);

} // namespace pose

#endif // PRIMITIVES_H
