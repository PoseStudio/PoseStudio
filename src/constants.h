// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file constants.h
 * @brief Cross-cutting compile-time constants: app identity, preference keys, shared UI
 *        geometry/colors/timings.
 *
 * Anything two or more subsystems agree on lives here rather than as duplicated magic numbers
 * (e.g. the grid delegates' cell geometry, the one separator grey every divider uses). Viewport-
 * internal tuning that nothing outside src/viewport/ needs stays next to its use; promote a value
 * here only once a second subsystem depends on it.
 */

#ifndef CONSTANTS_H
#define CONSTANTS_H

#include <QString>

// The version string is stamped by CMake from project(PoseStudio VERSION x.y.z) — the ONE place
// a release bump edits (CHANGELOG.md is the human-readable record of the same number). A build
// outside CMake would show the placeholder below, which the install ping's server rejects.
#ifndef POSESTUDIO_VERSION
#define POSESTUDIO_VERSION "0.0.0"
#endif

namespace Constants {
    // --- Application Info ---
    // const char* (not QString) avoids a heap allocation for strings that never change.
    inline constexpr const char* APP_NAME = "PoseStudio";
    inline constexpr const char* APP_VERSION = POSESTUDIO_VERSION;

    // Folder name of the default per-user asset library ("My PoseStudio Library"). Created in the
    // user's Documents on first launch (unless a library by this name is already registered) and
    // resolved through the AssetLibraries table thereafter — see src/core/librarypaths.h. Its HDRIs/
    // subfolder is the user-facing home for environment panoramas.
    inline constexpr const char* USER_LIBRARY_DIRNAME = "My PoseStudio Library";

    // The folders a library keeps each kind of content in — the built-in library's and the
    // user's alike, so the two have one shape: lighting environments in HDRIs/, materials in
    // Materials/.
    //
    // The lighting folder was "hdri" up to 0.4.4 and "HDRI" in the builds between that release
    // and this name. A user's library that has a folder of the EARLIER name, in any case, and
    // none of this one keeps using it (LibraryPaths::hdriDirectory): nothing of a user's is
    // renamed. The built-in library has this name alone.
    //
    // In the built-in library the folder's FIRST level says where the panoramas come from
    // ("HDRIs/Poly Haven/Studios/..."), as "Materials/Poly Haven" does; the levels below are the
    // categories.
    inline constexpr const char* LIBRARY_HDRI_DIRNAME = "HDRIs";
    inline constexpr const char* LIBRARY_HDRI_LEGACY_DIRNAME = "HDRI";
    inline constexpr const char* LIBRARY_MATERIALS_DIRNAME = "Materials";
    // The IMAGE BACKDROPS (2026-12-11): photographs the viewport and a render can show behind the
    // scene (the Environment tab's Backdrop group, Mode = Image). In both libraries; in the
    // built-in one its first level says where the pictures come from ("Backdrops/Wikimedia
    // Commons/Bedrooms/..."), as "HDRIs/Poly Haven" does. A picture anywhere in a folder of this name is
    // a backdrop to the library browsers (assets/assetpaths.h): listed as an asset with itself as
    // its thumbnail, and set as the backdrop by a double-click.
    inline constexpr const char* LIBRARY_BACKDROPS_DIRNAME = "Backdrops";
    // THE COLOR LUTS (2026-12-28): color grading tables (.cube) the Render window's Post
    // Processing tab lists under Color LUT. In both libraries; in the built-in one its first
    // level says where the tables come from ("LUTs/PoseStudio/..."), as "HDRIs/Poly Haven" does.
    // A table a user imports on the tab is copied into the user library's folder of this name.
    inline constexpr const char* LIBRARY_LUTS_DIRNAME = "LUTs";

    // THE BUILT-IN ASSET LIBRARY — the one that ships with the application and holds its stock
    // content, one folder per kind of asset: Reflex/ (the base figures, named after PoseStudio's
    // base character), Materials/, HDRIs/. This is its NAME, and it is said once for two things:
    //
    //   - the folder it is INSTALLED as, beside the executable: "<app>/Built-In";
    //   - what it is CALLED wherever a library is named (the Asset Manager's tree and
    //     breadcrumb, the Materials Library's stock root, a search result, a message) —
    //     BuiltInLibrary::displayName(). A name that cannot be taken for the user's own
    //     "My PoseStudio Library", which it stands right above in the Materials Library tab
    //     (it was "PoseStudio Library" at first: one word apart), and that says why nothing in
    //     it can be renamed or deleted — it came with the application.
    //
    // In the SOURCE TREE the same content is resources/assets — a developer's folder name, which
    // no user sees: a developer's build reads that folder in place, under this name, and the
    // release workflow copies its contents into the installed folder (core/builtinlibrary.h).
    // It is registered — re-synced to where it is — at every launch by initializeDatabase().
    // (Up to 0.4.4 the built-in library was a folder "Maquettes" with two placeholder figures.)
    // The build and the packaging say this name once each, since neither can read this header:
    // CMakeLists.txt (POSESTUDIO_BUILTIN_LIBRARY, the location file) and
    // .github/workflows/release.yml (the staging copy) — change them together.
    inline constexpr const char* BUILTIN_LIBRARY_DIRNAME = "Built-In";

    // --- Preference keys (rows in the Preferences table) ---
    // Parent directory of the most recently added asset-library folder. The "Add Asset Folder"
    // browser starts here next time, so adding sibling libraries doesn't re-navigate from home.
    // Defined once here because both add-folder entry points (Asset Manager + Preferences) use it.
    inline constexpr const char* PREF_LAST_ASSET_FOLDER_PARENT = "LastAssetFolderParent";

    // Folder of the most recently imported model file. File → Import's browser starts here next
    // time, so importing several models from one folder doesn't re-navigate from Documents.
    inline constexpr const char* PREF_LAST_IMPORT_DIR = "LastImportDir";

    // Folder of the most recently saved or loaded .pose file — File → Save Pose / Load Pose start
    // here next time (a pose library lives somewhere specific; Documents every time was a chore).
    inline constexpr const char* PREF_LAST_POSE_DIR = "LastPoseDir";

    // Folder of the most recently saved or opened .pss project — File → Save / Save As / Open
    // start here next time (a project's figures live somewhere specific, same as its pose files).
    inline constexpr const char* PREF_LAST_PROJECT_DIR = "LastProjectDir";
    /// File → Open Recent's list (core/recentprojects.h, 2026-12-13): the projects last opened or
    /// saved, most recent first, as a JSON array of paths.
    inline constexpr const char* PREF_RECENT_PROJECTS = "RecentProjects";
    /// Where the Materials tab's Choose-a-texture dialog opened last (2026-11-09).
    inline constexpr const char* PREF_LAST_TEXTURE_DIR = "LastTextureDir";
    /// How many rows the Materials tab's material list shows at once (2026-12-23; the grip under
    /// it: dragged, the list grows or shrinks by whole rows), and whether its filter row is open.
    inline constexpr const char* PREF_MATERIAL_LIST_ROWS = "MaterialListRows";
    inline constexpr const char* PREF_MATERIAL_LIST_FILTER = "MaterialListFilter";
    /// THE SCENE PANEL (2026-12-29; src/outliner/scenepanel.h), above the side panel's tabs: how
    /// its rows are listed (0 the user's own order, 1 by name, 2 by kind — a way of looking at the
    /// scene, no part of it), and how the room is shared between it and the tabs (the vertical
    /// splitter's state, base64 — the user's drag of the handle between them).
    inline constexpr const char* PREF_SCENE_PANEL_SORT = "ScenePanelSort";
    inline constexpr const char* PREF_SCENE_PANEL_SPLIT = "ScenePanelSplit";
    /// The folder of the Materials library the Materials tab's Save last wrote into (2026-11-13):
    /// the save dialog starts there next time — a category folder is saved into again and again
    /// — while it is still inside the library's Materials folder, where the dialog starts
    /// otherwise.
    inline constexpr const char* PREF_LAST_MATERIAL_DIR = "LastMaterialDir";
    /// Where a material file was last imported from (the Materials tab's Import button: .mtlx / .psm).
    inline constexpr const char* PREF_LAST_MATERIALX_DIR = "LastMaterialXDir";
    /// Where a package (.zip) was last exported to or installed from (the library's Export
    /// Package / Install Package).
    inline constexpr const char* PREF_LAST_PACKAGE_DIR = "LastPackageDir";
    /// Saving a material copies the texture files it uses into a `.textures` folder beside it
    /// ("1", the default when absent) or names them where they are ("0"). Preferences > Assets.
    inline constexpr const char* PREF_MATERIAL_COPY_TEXTURES = "MaterialCopyTextures";
    /// A saved material's icon — the picture of it on a ball beside its file — in pixels, square.
    inline constexpr int MATERIAL_ICON_SIZE = 255;
    /// THE RENDER WINDOW (src/render/renderwindow, 2026-11-11): what a render was last chosen by
    /// — the size preset's index (0 = the viewport's size), the samples, the device's id (absent =
    /// the best one there is), denoising (absent = on), a transparent background — and where
    /// Save Image opened last.
    inline constexpr const char* PREF_RENDER_SIZE = "RenderSize";
    inline constexpr const char* PREF_RENDER_SAMPLES = "RenderSamples";
    inline constexpr const char* PREF_RENDER_DEVICE = "RenderDevice";
    inline constexpr const char* PREF_RENDER_DENOISE = "RenderDenoise";
    inline constexpr const char* PREF_RENDER_TRANSPARENT = "RenderTransparent";
    inline constexpr const char* PREF_LAST_RENDER_DIR = "LastRenderDir";
    /// … and (2026-12-14) the CUSTOM SIZE's sides in pixels (the Size picker's "Custom…": the
    /// index one past the presets'), the kind of file Save Image wrote last ("png", "jpg", "exr":
    /// the one it offers next), and the window's own place and the width of its tab column
    /// (QWidget::saveGeometry / QSplitter::saveState, base64).
    inline constexpr const char* PREF_RENDER_CUSTOM_WIDTH = "RenderCustomWidth";
    inline constexpr const char* PREF_RENDER_CUSTOM_HEIGHT = "RenderCustomHeight";
    inline constexpr const char* PREF_RENDER_SAVE_FORMAT = "RenderSaveFormat";
    inline constexpr const char* PREF_RENDER_WINDOW_GEOMETRY = "RenderWindowGeometry";
    inline constexpr const char* PREF_RENDER_WINDOW_SPLIT = "RenderWindowSplit";
    /// The Render window's AI Enhance pass (src/render/enhance, 2026-12-11): its Strength (0-100,
    /// absent = the model's default) and the model chosen last (an EnhanceModelChoice key:
    /// "standard:<id>" or a model file's path; absent = the standard one). (Its on / off switch,
    /// "RenderEnhance", went on 2026-12-12: the pass runs when Render AI is pressed.)
    inline constexpr const char* PREF_RENDER_ENHANCE_STRENGTH = "RenderEnhanceStrength";
    inline constexpr const char* PREF_RENDER_ENHANCE_MODEL = "RenderEnhanceModel";
    /// With an IMAGE BACKDROP behind the render (2026-12-11): "keep" lays the pass's picture back
    /// over the render as it was outside the figure and its shadow (the backdrop as it is),
    /// "enhance" lets the pass change the backdrop too. Absent = "keep".
    inline constexpr const char* PREF_RENDER_ENHANCE_BACKDROP = "RenderEnhanceBackdrop";
    /// The AI Enhance pass's PROMPT (2026-12-12): the text the pass runs with when it is not the
    /// chosen model's own (absent or empty = the model's default), and the prompts the user has
    /// saved — a JSON array of {"name", "prompt"} (absent = none).
    inline constexpr const char* PREF_RENDER_ENHANCE_PROMPT = "RenderEnhancePrompt";
    inline constexpr const char* PREF_RENDER_ENHANCE_SAVED_PROMPTS = "RenderEnhanceSavedPrompts";
    /// The pass's NEGATIVE PROMPT (2026-12-13): "1" (absent) = the chosen model's own; "0" = the
    /// text in RenderEnhanceNegative, which may be empty (no negative prompt). A saved prompt
    /// carries its negative as "negative" beside "prompt".
    inline constexpr const char* PREF_RENDER_ENHANCE_NEGATIVE_OWN = "RenderEnhanceNegativeOwn";
    inline constexpr const char* PREF_RENDER_ENHANCE_NEGATIVE = "RenderEnhanceNegative";
    /// The pass's CLOSE-UPS of the hands and feet (2026-12-13): "1" (absent) on, "0" off.
    inline constexpr const char* PREF_RENDER_ENHANCE_CLOSEUPS = "RenderEnhanceCloseups";
    /// The pass's CLOSE-UP OF THE FACE (2026-12-16): "1" (absent) on, "0" off. On by default
    /// since the day it was built: a face small in the picture is the one the whole pass changes
    /// most. (A new key: the build that had it off by default stored that default.)
    inline constexpr const char* PREF_RENDER_ENHANCE_FACE_CLOSEUP = "RenderEnhanceFaceCloseupOn";
    /// The pass's FULL RESOLUTION (2026-12-16): "1" (absent) a render larger than the model's size
    /// is enhanced in tiles of the model's size; "0" at the model's size and enlarged.
    inline constexpr const char* PREF_RENDER_ENHANCE_FULL_RESOLUTION = "RenderEnhanceFullResolution";
    /// The device the pass runs on (2026-12-16): a device's name as the helper lists it ("Vulkan0",
    /// "CPU"); absent or "" = automatic, the runtime's best.
    inline constexpr const char* PREF_RENDER_ENHANCE_DEVICE = "RenderEnhanceDevice";
    /// "1" (absent) the AI model stays loaded through a render where it takes little of its card
    /// (enhanceservice.h's makeRoomForRender); "0" every render frees the card.
    inline constexpr const char* PREF_RENDER_ENHANCE_KEEP_LOADED = "RenderEnhanceKeepLoaded";
    /// The pass's SEED (2026-12-14): a whole number, 0-4294967295 (absent = 42, the seed every pass
    /// ran at before it was a setting).
    inline constexpr const char* PREF_RENDER_ENHANCE_SEED = "RenderEnhanceSeed";
    /// The pass's LORAS (2026-12-13): a JSON array of {"path", "weight"} — a slot each (the file's
    /// path, "" = none; the weight in percent). Absent = every slot empty. A saved prompt carries
    /// its LoRAs as "loras" beside "prompt".
    inline constexpr const char* PREF_RENDER_ENHANCE_LORAS = "RenderEnhanceLoras";
    /// The Render window's tab shown last (0 Cycles, 1 AI Enhance, 2 Cartoon, 3 Performance).
    inline constexpr const char* PREF_RENDER_TAB = "RenderWindowTab";
    /// Where a backdrop picture was last chosen (the Environment tab's Picture row, Browse…).
    inline constexpr const char* PREF_LAST_BACKDROP_DIR = "LastBackdropDir";
    /// The Render window's Post Processing tab (2026-12-28): which of its six groups are open —
    /// one number, bit n = group n in the tab's order (absent = Color Adjustments and Lens
    /// Effects) — and where a color LUT was last imported from (Import LUT…).
    inline constexpr const char* PREF_POST_GROUPS_OPEN = "PostGroupsOpen";
    inline constexpr const char* PREF_LAST_LUT_DIR = "LastLutDir";
    /// The side panel's tabs whose groups fold (2026-12-30): which groups of each are open — one
    /// number a tab, bit n = group n in the tab's order (absent = every group open;
    /// propertyrows::FoldMemory).
    inline constexpr const char* PREF_OBJECT_GROUPS_OPEN = "ObjectGroupsOpen";
    inline constexpr const char* PREF_JOINT_GROUPS_OPEN = "JointGroupsOpen"; ///< (the Properties tab's Joint page)
    inline constexpr const char* PREF_LIGHT_GROUPS_OPEN = "LightGroupsOpen";
    inline constexpr const char* PREF_CAMERA_GROUPS_OPEN = "CameraGroupsOpen";
    inline constexpr const char* PREF_ENVIRONMENT_GROUPS_OPEN = "EnvironmentGroupsOpen";
    inline constexpr const char* PREF_SOFTBODY_GROUPS_OPEN = "SoftBodyGroupsOpen";
    /// The unit the Properties tab's Dimensions are shown in (2026-12-30): "metric" (centimetres,
    /// metres from 10 m), "imperial" (feet and inches) or "psu" (PoseStudio units: a unit is a
    /// metre). Absent = metric.
    inline constexpr const char* PREF_DIMENSION_UNITS = "DimensionUnits";
    /// Where the Materials tab's Add Overlay dialog opened last (2026-11-11): overlays — tattoos,
    /// makeup — live in a library of their own, apart from a figure's texture maps.
    inline constexpr const char* PREF_LAST_OVERLAY_DIR = "LastOverlayDir";

    // Newline-separated list of content-root folders (each directly containing a "data/"
    // subfolder). The figure importer resolves a preset's cross-file references (geometry, morphs,
    // skin, UVs) against these, in addition to auto-detecting the root from the imported file's own
    // location. This is what lets a figure browsed from a presets-only folder (no co-located "data/")
    // still find its geometry. Populated by the on-import "locate content folder" recovery prompt.
    inline constexpr const char* PREF_FIGURE_CONTENT_ROOTS = "FigureContentRoots";

    // THE AI ENHANCE MODELS FOLDER (2026-12-12): the one folder every AI Enhance model is in —
    // the standard one, downloaded there, and the user's own files (EnhanceModelStore). Absent or
    // empty = the default, "<local application data>/AI Models". Preferences > Assets.
    inline constexpr const char* PREF_ENHANCE_MODELS_FOLDER = "EnhanceModelsFolder";

    // "1"/"0" — whether camera moves (orbit/pan/dolly, the view hotkeys, Home) count as unsaved
    // changes for the close/New prompt. Absent = off: the framing is still saved into the .pss
    // document, but fiddling with the view alone must not trip the prompt.
    inline constexpr const char* PREF_CAMERA_CHANGES_MARK_DIRTY = "CameraChangesMarkDirty";
    // --- Anonymous install ping (src/core/installping.h) ---
    // Random per-installation UUID the ping carries; created on first use. A Factory Reset wipes
    // the Preferences table, so a reset install counts as a new one — acceptable.
    inline constexpr const char* PREF_INSTALL_ID = "InstallId";
    // "1"/"0" — the Preferences → General toggle. Absent = on.
    inline constexpr const char* PREF_PING_ENABLED = "InstallPingEnabled";
    // The startup update check (src/core/updatecheck.h): "1"/"0", absent = on; and the one
    // release version the user chose to skip ("0.3.14"), silenced at startup until a newer one.
    inline constexpr const char* PREF_UPDATE_CHECK_ENABLED = "UpdateCheckEnabled";
    inline constexpr const char* PREF_UPDATE_SKIPPED_VERSION = "UpdateCheckSkippedVersion";
    /// Error reports (src/diagnostics/errorreporter.h): the user's answer to "may PoseStudio send
    /// error reports?" — "" never asked, "1" yes, "0" no — and how many were sent today
    /// ("yyyyMMdd:n", the daily limit's count).
    inline constexpr const char* PREF_ERROR_REPORTS = "ErrorReports";
    inline constexpr const char* PREF_ERROR_REPORTS_DAY = "ErrorReportsDay";
    /// The What's New window (src/help/whatsnewdialog.h): whether it opens on the first start of a
    /// new version ("1"/"0", absent = on), and the last version it was decided for.
    inline constexpr const char* PREF_WHATS_NEW_ENABLED = "WhatsNewEnabled";
    inline constexpr const char* PREF_WHATS_NEW_SEEN_VERSION = "WhatsNewSeenVersion";
    /// The Soft Body Physics tab (properties/softbodypanel): the switches (absent = on) and the dials in percent (absent = 100).
    inline constexpr const char* PREF_SOFTBODY_BREASTS = "SoftBodyBreasts";
    inline constexpr const char* PREF_SOFTBODY_BREAST_STRENGTH = "SoftBodyBreastSoftnessV3"; // the breasts' Softness dial, 0-200 (absent = 100). The key was "SoftBodyBreastStrength" until 2026-12-08, when the dial's 100 became what 120 had been (softbodysettings.h, kBreastSoftnessUnit), and "SoftBodyBreastSoftness" until 2026-12-09, when it became what 140 was then: a value stored under an old key is in an old unit and is not read
    inline constexpr const char* PREF_SOFTBODY_BUTTOCKS = "SoftBodyButtocks";
    inline constexpr const char* PREF_SOFTBODY_ENABLED = "SoftBodyEnabled";                 // the Soft Body Physics tab's master switch (absent = on)
    inline constexpr const char* PREF_SOFTBODY_BREAST_BOUNCE = "SoftBodyBreastBouncinessV3"; // the breasts' Bounce dial, 0-200 (absent = 100). "SoftBodyBreastBounce" until 2026-12-08, when the dial's 100 became what 50 had been (kBreastBounceUnit), and "SoftBodyBreastBounciness" until 2026-12-09, when it became what 90 was then
    inline constexpr const char* PREF_SOFTBODY_BREAST_SQUISH = "SoftBodyBreastSquishiness"; // the breasts' Squish dial, 0-200 (absent = 100): how far a breast gives and changes shape under a limb. "SoftBodyBreastSquish" until 2026-12-08, when the dial's 100 became what 90 had been (kBreastSquishUnit)
    inline constexpr const char* PREF_SOFTBODY_BREAST_WEIGHT = "SoftBodyBreastWeight"; // the breasts' Weight dial, 0-200 (absent = 100): how far they settle under gravity beyond the sculpt (2026-12-13)
    inline constexpr const char* PREF_SOFTBODY_BUTTOCK_STRENGTH = "SoftBodyButtockStrength"; // the buttocks' own Softness dial, 0-200 (absent = 100)
    inline constexpr const char* PREF_SOFTBODY_THIGHS = "SoftBodyThighs";                    // SOFT THIGHS: the thighs jiggle with the legs' movement (absent = on)
    inline constexpr const char* PREF_SOFTBODY_THIGH_STRENGTH = "SoftBodyThighSoftness";     // ... and their own Softness dial, 0-200 (absent = 100). The key was "SoftBodyThighStrength" for the one day the dial's 100 was 1.67 times this one's (2026-12-01: the 60 found right then is the 100 of now — a value stored under the old key is in the old unit and is not read)
    inline constexpr const char* PREF_SOFTBODY_FOLDS = "SoftBodyFolds";                      // FOLD CONTACT: a folded knee's or elbow's skins press and spread (absent = on)
    inline constexpr const char* PREF_SOFTBODY_FOLD_STRENGTH = "SoftBodyFoldStrength";       // ... and its Amount dial, 0-200 (absent = 100)
    inline constexpr const char* PREF_SOFTBODY_HAIR = "SoftBodyHair";                        // THE HAIR: a figure's card hair hangs, swings and lies on the body (absent = on)
    inline constexpr const char* PREF_SOFTBODY_HAIR_HOLD = "SoftBodyHairHold";               // ... and its Style Hold dial, 0-200 (absent = 100)
    inline constexpr const char* PREF_SOFTBODY_HAIR_WEIGHT = "SoftBodyHairWeight";           // ... its Weight dial, 0-200 (absent = 100)
    inline constexpr const char* PREF_SOFTBODY_HAIR_SWAY = "SoftBodyHairSway";               // ... and its Sway dial, 0-200 (absent = 100)
    /// VR Mode (src/core/vrsettings.h): whether the headset runtime is consulted at startup
    /// ("1"/"0", absent = OFF — opt-in, takes a restart), and the per-eye render scale ("1.00",
    /// a fraction of the headset's recommended resolution, applied when VR Mode next starts).
    inline constexpr const char* PREF_VR_ENABLED = "VrEnabled";
    inline constexpr const char* PREF_VR_RENDER_SCALE = "VrRenderScale";
    /// "1"/"0", absent = off: skip the subsurface blur and bloom in the headset (a lighter GPU's
    /// frame rate over skin realism); applies when VR Mode next starts.
    inline constexpr const char* PREF_VR_REDUCED_EFFECTS = "VrReducedEffects";
    /// The MOST of the eye's size the headset's photo layer — a Gaussian splat scene — is drawn
    /// at (0.25..1, absent = 1): VR Mode's dynamic scale lowers it from here while a frame runs
    /// late (the splats' fill is what a headset frame cannot afford at full size on most GPUs,
    /// hdrtarget.h) and brings it back as the GPU finds room; applies when VR Mode next starts.
    inline constexpr const char* PREF_VR_SPLAT_SCALE = "VrSplatScale";
    /// Preferences → Selection (src/core/selectionsettings.h): how the viewport marks what is
    /// selected — the outline around the selected object and the highlight on the part a selected
    /// joint moves, each a color ("#rrggbb", absent = the accent) and an opacity in percent
    /// (absent = 100 for the outline, 75 for the highlight).
    inline constexpr const char* PREF_SELECTION_OUTLINE_COLOR = "SelectionOutlineColor";
    inline constexpr const char* PREF_SELECTION_OUTLINE_OPACITY = "SelectionOutlineOpacity";
    inline constexpr const char* PREF_JOINT_HIGHLIGHT_COLOR = "JointHighlightColor";
    inline constexpr const char* PREF_JOINT_HIGHLIGHT_OPACITY = "JointHighlightOpacity";
    /// ... and each mark's switch ("1"/"0", absent = on): off, the mark is not drawn and its
    /// color and opacity are kept.
    inline constexpr const char* PREF_SELECTION_OUTLINE_ENABLED = "SelectionOutlineEnabled";
    inline constexpr const char* PREF_JOINT_HIGHLIGHT_ENABLED = "JointHighlightEnabled";
    /// ... and THE HOVER HIGHLIGHT, the faint tint on the part whose joint a click at the pointer
    /// would select: its color (absent = white), its opacity in percent (absent = 50) and its
    /// switch (absent = on).
    inline constexpr const char* PREF_JOINT_HOVER_COLOR = "JointHoverColor";
    inline constexpr const char* PREF_JOINT_HOVER_OPACITY = "JointHoverOpacity";
    inline constexpr const char* PREF_JOINT_HOVER_ENABLED = "JointHoverEnabled";

    // =========================================================================
    // UI DIMENSIONS & LAYOUT
    // =========================================================================
    
    // The logical edge of a grid thumbnail: both the icon rect AssetGridDelegate paints into and
    // the square canvas AssetThumbnailLoader renders (at the device pixel ratio). One value, so
    // a thumbnail is never resampled a second time to fit its cell.
    inline constexpr int GRID_ICON_DISPLAY_SIZE = 120;

    // Grid View Cell Sizes
    inline constexpr int GRID_CELL_WIDTH = (GRID_ICON_DISPLAY_SIZE + 10);

    // Grid cell text layout — shared between AssetGridDelegate::sizeHint and ::paint
    // so the two never drift apart.
    inline constexpr int GRID_ICON_TOP_MARGIN   = 8;
    inline constexpr int GRID_ICON_TEXT_GAP     = 6; // breathing room between thumbnail and label
    inline constexpr int GRID_TEXT_BOTTOM_MARGIN = 6;

    // =========================================================================
    // UI COLORS (C++ & Rich Text)
    // =========================================================================
    // THE app accent blue: the QSS hover borders and check glyphs, the DragNumberBox editor
    // border, the tooltip's extension text, and (sRGB-decoded to linear in the render core) the
    // viewport's selection outline. QSS can't read C++ constants, so the same value is spelled
    // out in the stylesheets — change them together. Distinct from the darker selection FILL
    // blue (#314D7A) the menus and DragNumberBox range fill use.
    inline constexpr const char* COLOR_ACCENT = "#5b87cc";

    // A brighter, more saturated blue used ONLY for the Asset Manager's drag-reorder drop line and
    // its tree drop highlight — it has to read over the selection fill, which the accent doesn't.
    // Not the app accent; don't reach for it for anything else.
    inline constexpr const char* COLOR_ACCENT_BLUE = "#497fd4";

    // Thumbnail Grid Canvas
    inline constexpr const char* COLOR_THUMB_BG_START = "#2a2d30"; // Top gradient color
    inline constexpr const char* COLOR_THUMB_BG_END   = "#0d0d0e"; // Bottom gradient color

    // Tooltips
    inline constexpr const char* COLOR_TOOLTIP_MUTED  = "#888888"; // Grey path text

    // Separator lines — one grey for every divider drawn in C++ (the HDRI menu's category
    // rules) AND, by value, the QSS ones (QMenu::separator in _menumanager.qss, the Asset
    // Manager's tree/search dividers in _assetmanager.qss): a clearly visible mid grey, since a
    // near-black hairline vanishes against the app's dark surfaces. Change all three together.
    inline constexpr const char* COLOR_SEPARATOR = "#6a6b6e";

    // =========================================================================
    // TIMING & DELAYS
    // =========================================================================

    // How many milliseconds to hover before a tooltip appears (Qt's default is ~700; 750 until
    // 2026-12-14, when the user found it "slightly too fast" and asked for half again).
    inline constexpr int TOOLTIP_WAKE_DELAY_MS = 1125;
    inline constexpr int TOOLTIP_SLEEP_DELAY_MS = 0;
    inline constexpr int TOOLTIP_HIDE_DELAY_MS = 10;

    // How long an asset drag must hover over a collapsed tree node before it springs open, so the
    // user can drill into a child node without dropping (classic "spring-loaded folder" behavior).
    inline constexpr int DRAG_AUTO_EXPAND_HOVER_MS = 700;

}

#endif // CONSTANTS_H