// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file ikscript.h
 * @brief IkScript — the state of the scripted in-app posing test (POSESTUDIO_IK_SCRIPT=<file>),
 *        kept out of VulkanWindow's header.
 *
 * Developer tooling, like IkDiagnostics: VulkanWindow owns one through a unique_ptr that is null
 * unless the environment asks for it. The script drives the REAL viewport — the picker at a
 * pixel, the press path, the camera-parallel drag plane, the 60 Hz tick, the solve, the release
 * settle, render and present — with NO desktop input (nothing is injected into the OS: the
 * window's own gesture functions are called with scripted cursor positions), reports what a
 * user would see as numbers, and saves rendered frames as PNGs read back from the GPU
 * (VulkanRenderer::requestCapture), so a covered window captures as well as a visible one.
 * The runner is three translation units of VulkanWindow: vulkanwindow_script.cpp (the loader and
 * the step driver), vulkanwindow_script_commands.cpp (what each command does) and
 * vulkanwindow_script_metrics.cpp (what each metric reads). tools/ikscripts/README.md is the
 * command reference.
 */

#ifndef IKSCRIPT_H
#define IKSCRIPT_H

#include <QImage>
#include <QPointF>
#include <QString>
#include <QStringList>

#include <glm/glm.hpp>

#include "scene/postsettings.h" // PostSettings (the `post` command's undo bracket)
#include "scene/toonsettings.h" // ToonSettings (the `toon` command's undo bracket)

#include <memory>
#include <vector>

namespace pose {

struct IkScript {
    /// Null unless POSESTUDIO_IK_SCRIPT names a readable file.
    static std::unique_ptr<IkScript> fromEnvironment();
    /// Where a command finds the file it names: @p name itself when it is an absolute path, else
    /// a TEST ASSET's — against POSESTUDIO_IK_SCRIPT_ASSETS (the folder the asset generators under
    /// tools/ wrote), else against the run's folder (outDir).
    QString assetPath(const QString& name) const;
    /// A file of THE RUN'S FOLDER (outDir) by its name relative to it: where a script's own
    /// outputs go and are read back — shots, the ui/ and render/ pictures, saved projects and
    /// materials. runPath is the path as the folder was given (a relative
    /// POSESTUDIO_IK_SCRIPT_OUT gives a relative path, which is what the log prints);
    /// absoluteRunPath the same made absolute (a path handed to the library's file operations,
    /// or compared with another).
    QString runPath(const QString& name) const;
    QString absoluteRunPath(const QString& name) const;
    /// A file a script may have MADE or been GIVEN (`applymaterial`): the one in the run's
    /// folder if a file of that name is there (what `savematerial` wrote), else the test asset
    /// of that name (POSESTUDIO_IK_SCRIPT_ASSETS; the run's folder again without one).
    QString runOrAssetPath(const QString& name) const;

    QStringList lines;      ///< The script, one command a line (# comments and blanks dropped).
    int         next = 0;   ///< The next line to run.
    QString     outDir;     ///< Where shots and the report go (POSESTUDIO_IK_SCRIPT_OUT, else the script's folder).
    int         retries = 0;
    int         waitTicks = 0;         ///< The ticks a `wait` has left (scriptWaitTick: each one also advances a fall in flight).
    bool        waitForTraced = false; ///< `tracedwait`: the wait also ends once the Rendered mode's picture is finished.
    /// `softtail live`: THE SOFT TAIL (the window's: a soft body still moving after a drag, a fall
    /// or a dial ticks on by itself) advances only in a `wait`, so a script can read a bounce that
    /// goes on after a release, a press or a dial. By default (`softtail drain`) it is ticked to
    /// rest before the next line — the soft body at rest after every line that moved it, as when
    /// the drag's own settle ticked it — so a line's readings and shots do not depend on it.
    bool        softTailLive = false;
    int         waitedTicks = 0;       ///< … and how many ticks it took (the log's).
    // The last `render` (a production render through the engine): whether it finished, how long
    // it took, the picture's mean display value (0-255), and its covered share (percent of pixels
    // that differ from the top-left corner's — the backdrop).
    double      renderOk = 0.0;
    double      renderSeconds = 0.0;
    double      renderMean = 0.0;
    double      renderCovered = 0.0;
    double      renderSplats = 0.0;  ///< 1 if the last render had the scene's Gaussian splats composited into it
    // … and its AI Enhance pass (`render … enhance <strength>`): whether the picture saved is the
    // pass's, the pass's own seconds, the render's own picture's mean, and how far the two differ
    // (the mean absolute difference per channel, in levels).
    double      renderEnhanced = 0.0;
    double      renderEnhanceSeconds = 0.0;
    double      renderPlainMean = 0.0;
    double      renderEnhanceDiff = 0.0;
    double      renderEnhanceParts = 0.0;    ///< the hands, feet and face the last render showed (AI Enhance's close-ups)
    double      renderEnhanceCloseups = 0.0; ///< … and how many close-ups the pass's result was made with
    double      renderEnhanceTiles = 0.0;    ///< … and how many tiles (FULL RESOLUTION; 0: one whole pass)
    double      renderEnhanceLoras = 0.0;    ///< … the LoRAs it was made with (`lora=`)
    double      renderEnhanceLorasLeftOut = 0.0; ///< … and the LoRAs asked for that the pass left out
    double      renderEnhanceSeed = -1.0;    ///< … the seed its result was made at (`seed=`; -1: no result)
    double      renderEnhanceBackdropDiff = -1.0; ///< the same over the backdrop alone (render coverage 0); -1: no image backdrop
    double      renderBackdropCovered = 0.0;      ///< the share of the picture the render covers over an image backdrop
    // … and a CARTOON render's comparison (`render … cartoon`: the same view in PBR Shaded, what
    // the Render window's Compare shows): 1 if it has one, its mean display value, how far it and
    // the picture differ (the mean absolute difference per channel, in levels), its covered share.
    double      renderCompare = 0.0;
    double      renderCompareMean = 0.0;
    double      renderCompareDiff = 0.0;
    double      renderCompareCovered = 0.0;
    QImage      renderImage;         ///< The last render's picture (the `probe`'s reading)
    ToonSettings toonBefore;         ///< The cartoon settings before the last `toon` line (`toon undo` registers them)
    PostSettings postBefore;         ///< The post processing before the last `post` line (`post undo` registers it)
    QImage      shotImage;           ///< The last `shot`'s picture (`shot.darkest`, `shot.below.<n>`)
    QImage      shotReference;       ///< The shot kept by `shotref`: what `shot.fromref` / `shot.likeref` measure the last shot against
    QImage      shotBase;            ///< … and the shot kept by `shotbase`: the picture WITHOUT the thing compared (`shot.likeref`)
    QImage      renderReference;     ///< The same for renders: `renderref` (`render.fromref`, `render.likeref`)
    QImage      renderBase;          ///< … and `renderbase`
    // The last `savematerial` / `applymaterial` (a `.psm` material file and its ball icon).
    double      matFileOk = 0.0;       ///< 1 if the file was written / applied
    double      matFileEmbedded = 0.0; ///< maps the save left out (images without a file, when it may not write one)
    double      matFileMissing = 0.0;  ///< maps an applied file names that are not on disk
    double      matFileCopied = 0.0;   ///< texture files the save copied into the material's texture folder
    double      matFileReused = 0.0;   ///< … found there already (the same bytes)
    double      matFileWritten = 0.0;  ///< images without a file of their own, written out
    double      matFileLinked = 0.0;   ///< maps named where they are
    double      matFileRelocated = 0.0; ///< maps an applied file names that were found by name, elsewhere
    double      matFileMaterials = 0.0; ///< how many materials the applied file holds (a MaterialX document's)
    double      matFileNotes = 0.0;     ///< what an applied MaterialX material could not carry, counted
    // The last `applymaterial` of a MATERIAL PRESET (VulkanWindow::MaterialPresetReport): its
    // surfaces, those found as zones, the zones and objects changed, those found nowhere, and the
    // found ones that set nothing a PoseStudio material reads.
    double      matPresetSurfaces = 0.0;
    double      matPresetMatched = 0.0;
    double      matPresetZones = 0.0;
    double      matPresetModels = 0.0;
    double      matPresetUnmatched = 0.0;
    double      matPresetInert = 0.0;
    double      matIconOk = 0.0;       ///< 1 if the icon was rendered and written
    double      matIconEngine = 0.0;   ///< 1 if the render engine made it, 0 the built-in ball shader
    QImage      matIcon;               ///< the icon (`maticon.size`, `maticon.<r|g|b|a>.<x%>.<y%>`)
    bool        probeSet = false;    ///< `probe <x> <y> <z>`: a WORLD point …
    float       probe[3] = {0.0f, 0.0f, 0.0f}; ///< … whose pixel `render.probe.<r|g|b|lum>` reads off the last render

    // --- A drag in flight ------------------------------------------------------------------
    bool      dragging = false;   ///< Between `press` and `release`.
    QPointF   cursorPx;           ///< The scripted cursor now (window pixels).
    glm::vec3 cursorWorld{0.0f};  ///< The world-space cursor now (`dragw` moves it directly; `drag` through the drag plane).
    // The move in progress (a `drag`/`dragw` line): from -> to over moveTicks, then holdTicks.
    bool      moving = false;
    bool      worldMove = false;
    QPointF   fromPx, toPx;
    glm::vec3 fromWorld{0.0f}, toWorld{0.0f};
    int       moveTicks = 0;
    int       holdTicks = 0;
    int       tick = 0;
    // What the drag did, for `report` and `expect`.
    float     jumpMax = 0.0f;                ///< Worst single-tick move of any joint (m).
    int       jumpBone = -1;                 ///< ... which joint, and at which tick of the drag.
    int       jumpTick = 0;
    int       dragTicks = 0;                 ///< Ticks since the press.
    std::vector<glm::vec3> lastPositions;    ///< Joint positions at the previous tick.
    std::vector<glm::vec3> pressPositions;   ///< Joint positions at the press.

    // --- Waiting -------------------------------------------------------------------------------
    bool    awaitingSettle = false; ///< `release`: until the settle finishes.
    bool    awaitingShot = false;   ///< `shot`: until the captured frame arrives.
    QString shotPath;               ///< ... and where the shot goes.
    int     shotSerial = 0;         ///< ... which `shot` it is (the give-up timer's: a shot no frame comes for)

    // --- Expectations (`expect`): a script is a TEST, its exit code the number that failed ------
    // (`failures` also counts what is no expectation and still fails the run: a shot no frame
    // came for, an unknown or malformed command, a `ui` line whose widget is not there.)
    int  expectations = 0;
    int  failures = 0;
    bool finished = false; ///< The verdict is out: nothing steps any more (POSESTUDIO_IK_SCRIPT_TEARDOWN ends through the event loop).
    // What ViewportWidget's hooks could not do with the last `ui` / `app` line (VulkanWindow::scriptUiProblem).
    QString uiProblem;
    bool    uiProblemFails = false;
};

} // namespace pose

#endif // IKSCRIPT_H
