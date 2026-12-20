// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file runmode.h
 * @brief What kind of run this is: a person's, or one that a script or a probe drives.
 *
 * Several parts of the shell behave differently when nobody sits in front of the window — no
 * boot splash to click away, no What's New window over the frames a run reads, preferences that
 * stay the run's own, a database no other run can change under it. They all ask HERE which kind
 * of run it is, so the rule is said once and a new lever is added in one place. (The viewport's
 * own tests of POSESTUDIO_IK_SCRIPT start and drive the script; they are not about the kind of
 * run.)
 */

#ifndef RUNMODE_H
#define RUNMODE_H

#include <QtGlobal>

namespace RunMode {

/// A SCRIPTED run — POSESTUDIO_IK_SCRIPT=<file>, the in-app test of tools/ikscripts: the script
/// drives the application through its own gestures and reads its frames back, usually on a
/// desktop someone else is working at.
inline bool scripted() {
    return qEnvironmentVariableIsSet("POSESTUDIO_IK_SCRIPT");
}

/// A PROBING run: a scripted one, or one of the other runs that drive the application
/// themselves and exit — the in-app bench (POSESTUDIO_IK_BENCH), a skeleton dump
/// (POSESTUDIO_DUMP_SKELETON), and the picture levers of shell/devlevers.h (POSESTUDIO_MANUAL_SHOT,
/// POSESTUDIO_LICENSE_SHOT, POSESTUDIO_WHATS_NEW_SHOT). Nothing may come up over the window in
/// one (no update prompt, no What's New window of its own accord), it is nobody's launch (no
/// install ping), and NOTHING WAITS FOR AN ANSWER: the unsaved-changes prompt is not asked
/// (DocumentActions::confirmDiscardChanges) — a picture lever quits through the window's close,
/// and with a file on the command line, whose import marks the scene changed, it would have
/// stopped at that prompt for an answer nobody gives.
inline bool probing() {
    return scripted() || qEnvironmentVariableIsSet("POSESTUDIO_IK_BENCH") ||
           qEnvironmentVariableIsSet("POSESTUDIO_DUMP_SKELETON") || qEnvironmentVariableIsSet("POSESTUDIO_MANUAL_SHOT") ||
           qEnvironmentVariableIsSet("POSESTUDIO_LICENSE_SHOT") || qEnvironmentVariableIsSet("POSESTUDIO_WHATS_NEW_SHOT");
}

/// An ISOLATED run: a probing one, kept apart from what the person at this machine has stored
/// — every scripted run, bench, skeleton dump and picture lever, unless
/// POSESTUDIO_IK_SCRIPT_PREFS=1 asks for one that reads and writes as any other run does (how
/// the storing itself is checked). Two things follow from it, each said where it is done:
///  - THE PREFERENCES are the run's own: it stores none and reads none but the few it cannot
///    run without — the figure content roots, which a skeleton dump needs to find its figure
///    (PreferencesManager::isolatedRun, core/preferencesmanager.h);
///  - THE DATABASE is a private copy, held in memory: the run sees the user's asset folders,
///    collections and favorites as they are and can change none of them in the file — nor can
///    another run, started beside it, change what it sees (initializeDatabase, core/database.h).
/// (Until 2026-12-01 only a SCRIPTED run was isolated: a bench, a dump or a picture lever still
/// opened the user's database and pointed its built-in library's row at its own build's folder,
/// under whatever copy of PoseStudio the person at the machine had open.)
inline bool isolated() {
    return probing() && qEnvironmentVariableIntValue("POSESTUDIO_IK_SCRIPT_PREFS") == 0;
}

} // namespace RunMode

#endif // RUNMODE_H
