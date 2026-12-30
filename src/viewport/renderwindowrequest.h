// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#pragma once

// WHAT THE RENDER WINDOW IS WANTED FOR — the viewport's renderWindowRequested(int): from the
// strip's Render button and the scripted test's `renderwindow` (the shell does it:
// MenuManager::requestRenderWindow). The Render window itself is the shell's (src/render/), and
// the viewport knows nothing of it but these numbers.
namespace pose::renderwindowrequest {

/// Render → Show Render Window: an open window raised as it is; a closed one opened — blank,
/// since closing it cleared its render — and rendering the scene as it is now.
constexpr int kShow = 0;
/// Render → Render Image (F12; the strip's Render button): the window opened and a render of the
/// scene as it is now begun.
constexpr int kRender = 1;
/// The scripted test's plain `renderwindow`: the window opened, NOTHING started — a test's door
/// to the window's controls, which no menu or button opens it by.
constexpr int kOpenQuietly = 2;
/// The scripted test's `renderwindow close`: the window closed as its close button closes it
/// (its render ended and cleared: RenderWindow::closeEvent).
constexpr int kClose = 3;
/// Render → Cartoon Settings… (the scripted test's `renderwindow cartoon`): an open window brought
/// to its Cartoon tab; a closed one opened on it, blank, and making a Cartoon render of the scene.
constexpr int kCartoonSettings = 4;

} // namespace pose::renderwindowrequest
