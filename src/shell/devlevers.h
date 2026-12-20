// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file devlevers.h
 * @brief The shell's DEVELOPER LEVERS that take a picture of a window and exit — how a window
 *        that no scripted test reaches is LOOKED at without a desktop.
 *
 * Each is an environment variable naming a PNG to write. With one set, the application starts
 * as usual, opens the window in question, saves a picture of it and quits:
 *
 *   POSESTUDIO_MANUAL_SHOT=<png>      the User Manual (src/help/helpwindow), at its first page —
 *                                     or the page POSESTUDIO_MANUAL_PAGE=<id> names, with
 *                                     POSESTUDIO_MANUAL_SEARCH=<words> typed into its search
 *                                     field (the docs/manual/README.md workflow);
 *   POSESTUDIO_LICENSE_SHOT=<png>     Help → License (src/help/licensenotice);
 *   POSESTUDIO_WHATS_NEW_SHOT=<png>   the What's New window (src/help/whatsnewdialog), together
 *                                     with POSESTUDIO_WHATS_NEW=1 — which by itself raises that
 *                                     window at startup whatever version is remembered, and
 *                                     leaves the application running.
 *
 * They are part of the shell's startup (main.cpp arms them once the window is up) and are kept
 * apart from it here because none is part of what the application does for a user. The levers
 * that change how the application BEHAVES are read where they act: POSESTUDIO_TAB in main.cpp
 * (the side tab a run starts on), the scripted test's in the viewport (tools/ikscripts/README.md),
 * and core/runmode.h says which of them make a run a "probing" one.
 */

#ifndef DEVLEVERS_H
#define DEVLEVERS_H

class QMainWindow;

namespace DevLevers {

/// Arms the levers that are set in the environment (see the file comment): each is a timer on
/// @p mainWindow that opens its window a moment after startup, saves the picture and — for the
/// picture levers — quits the application. With none set this does nothing. Call it once, after
/// the main window is shown.
void arm(QMainWindow& mainWindow);

} // namespace DevLevers

#endif // DEVLEVERS_H
