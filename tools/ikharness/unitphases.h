// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file unitphases.h
 * @brief The harness's unit phases: the IK math primitives and the solver, tested without a
 *        figure (Euler round-trips for all six rotation orders incl. gimbal lock, graph
 *        re-rooting, the support polygon, the joint-space solver on a synthetic rig), the rig
 *        standard's roles and name rules on constructed skeletons, the soft body's acceleration
 *        reader - and the report's own verdict on a gate.
 */

#ifndef IKHARNESS_UNITPHASES_H
#define IKHARNESS_UNITPHASES_H

#include "report.h"

namespace ikharness {

void testEulerRoundTrip(Report& report);
void testSkeletonGraph(Report& report);
void testBalance(Report& report);
/// A pose brought back to exactly zero is the bind, bit for bit (Armature::recomposePoseLocal).
void testZeroEulerIsBind(Report& report);
/// The whole-body joint-space solver (jointsolver.h) on a synthetic branched chain with
/// random oriented frames and every rotation order: FK parity with the engine's composition,
/// the analytic Jacobian against finite differences, convergence onto a reachable target
/// with a pin held, and PATH INDEPENDENCE (the target returned, the pose returns).
void testJointSolver(Report& report);
/// The report's own verdict (gatePasses): a gate on a value that is no number FAILS, whichever
/// way the gate reads; an information row never fails.
void testGateVerdict(Report& report);
/// THE RIG STANDARD'S ROLES on stick figures built in code, for shapes no reference rig has: a
/// body with no neck and no head (the chest top carries the two collars alone), hands whose
/// fingers fan from the second of two palm bones, and a rig that wears the standard's names but
/// for a name another bone carries (IkRig::build's reading of it: massed by role all the same).
void testRigRoles(Report& report);
/// A bone name's SEGMENT WORD (namerules::segmentWord): the forms every convention uses, the
/// part-first ones among them (`Leg_Upper`, `Arm_Lower`, `Arm_Fore`).
void testSegmentWords(Report& report);
/// THE SOFT BODY'S ACCELERATION READER (armaturestate::SoftBodyAccelReader): a still joint and a
/// trembling one read nothing, a jolt reads over the dead band and under the cap.
void testSoftBodyAccelReader(Report& report);

} // namespace ikharness

#endif // IKHARNESS_UNITPHASES_H
