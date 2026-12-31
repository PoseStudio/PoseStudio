# PoseStudio's architecture: a map of the code

This document is for someone who is about to change PoseStudio's code and has not seen it before.
It says what the program is made of, where a given kind of change goes, which rules of the code
base are load-bearing and why, and how to build and test what you changed. It is a map, meant to
be read once and then kept open as a reference: sections 1, 3, 4 and 5 are the twenty-minute
read, sections 2 and 6 are tables to come back to, and section 7 leads to the other documents.

What it is not:

- **Not the user's view.** How PoseStudio is used is in the manual, `docs/manual/` (the same
  pages the application shows under Help → User Manual).
- **Not the design history.** Why each part is the way it is — every round of the posing engine,
  every measurement, every rejected variant — is recorded in `CLAUDE.md` at the repository root.
  That file is over a megabyte: search it for a name, do not read it through.
- **Not a copy of what the code says about itself.** Every source file begins with a comment that
  says what the file is, and the large classes keep a map of their own files in their header.
  This document points at those maps instead of repeating them, so it cannot drift from them.

Throughout, a path such as `scene/armature.h` is relative to `src/viewport/` when it names engine
code and is written in full (`src/core/database.h`) elsewhere; every folder under `src/` is on the
compiler's include path, so the code itself includes headers by bare name.

## 1. The program in one page

PoseStudio is one desktop process: a Qt 6 Widgets application (C++17, CMake) whose 3D viewport is
drawn with Vulkan.

```
src/main.cpp                 wiring only: the startup order, the tabs, the signal connections
  core/                      services with no window: the settings database, preferences,
                             library folders, which file extension takes which route
  diagnostics/               the session's log file, crash handlers, timings, error reports
  shell/                     the application's chrome: the menu bar, the document
                             (New / Open / Save), the theme
  assets/                    the library browsers        ┐ the tabs of the
  properties/                the property tabs           ┘ side panel
  preferences/  help/  render/    the windows a menu opens
  widgets/                   the controls the panels share
  viewport/                  the 3D view
      ViewportWidget         the ONE class the rest of the application talks to
      VulkanWindow           Qt's side of the engine: input, gestures, undo, the posing tick
      ─────────────────────  no Qt below this line  ─────────────────────
      rendering/             Vulkan: device, targets, passes, the frame
      scene/                 what is drawn and posed: models, materials, the skeleton
      scene/ik/              the full-body IK: the rig's policy and the solver
      scene/hair/            the hair: card hair as chains that hang, swing and lie on the body
      import/                the file readers
      util/  vr/  shaders/   small shared helpers; OpenXR; GLSL
engines/cycles/              the render engine plugin (built apart, loaded at run time)
engines/enhance/             the AI Enhance helper process (built apart, started at run time)
```

### The main window

`main.cpp` builds a `QMainWindow` holding a horizontal splitter: the viewport on one side, a
`QTabWidget` of six tabs on the other — *Properties*, *Asset Manager*, *Materials*,
*Materials Library*, *Soft Body Physics*, *Environment* (the Scene panel stands above them, in a
vertical splitter). The two library tabs are the same class built twice (`AssetManagerWidget`, told
apart by an `AssetManagerScope`); the others are panel classes in `src/properties/`. The
*Properties* tab (`PropertiesPanel`) shows whatever is selected — a page for a figure or an object
(`ObjectPanel`: Transform — with a figure's one Scale — and Dimensions), a selected joint (`JointPanel`:
its three rotation dials), a light (`LightsPanel`), a camera (`CameraPanel`), a
fitted hairstyle (a note) or nothing — reading the selection off the Scene panel's view of the
scene (`ViewportWidget::outlineView`). The menu bar (`MenuManager`) opens the three separate
windows: Preferences (`PreferencesDialog`), the User Manual (`HelpWindow`) and the Render window
(`RenderWindow`). The Render window is laid out as the main window is — the picture, and a tab
column on the right (*Cycles*, *AI Enhance*, *Cartoon*, *Post Processing*, *Performance* — the tab
in front decides what the footer's Render button makes) built from the same `propertyrows`
builders; its *Cartoon* tab is `ToonPanel` (`src/properties/toonpanel`), which `MenuManager::
openRenderWindow` makes with the viewport and hands over (`RenderWindow::setCartoonPanel`), since
the Render window knows nothing of the viewport: everything it needs of the scene — a capture for
Cycles, a Cartoon picture, the cartoon maps' state, the viewport's size, the render stamp, undo —
arrives as one struct of functions, `RenderWindow::Sources`, set by `MenuManager`. Closing the
window ends and clears its render (`RenderSession::clear`), so it always opens blank; the shell
opens it for one of a few reasons (`src/viewport/renderwindowrequest.h`: render the scene, show it,
make a Cartoon render, a test's quiet door), and an open window is raised as it is.

The viewport is a *native* child window, so the operating system composites it above ordinary
sibling widgets. Anything that must appear over it — the control strip in its corner
(`ViewportStrip`), the boot splash (`SplashOverlay`) — is therefore a top-level tool window kept in
place by code, not a child widget.

### The viewport's two layers

The files directly in `src/viewport/` are the **Qt-facing layer**: `ViewportWidget` (a plain
`QWidget`, the facade), `VulkanWindow` (the `QWindow` with the Vulkan surface), the control strip,
the four import services, the texture decode layer and the panorama loader.

Everything in the folders beneath it — `rendering/`, `scene/`, `scene/ik/`, `scene/hair/`,
`import/`, `util/`, `vr/` — is the **Qt-free engine core**: Vulkan, the standard library and
GLM, and no `#include` of a Qt header anywhere. It takes `std::string` paths and decoded pixel
buffers, not `QString` or `QImage`.

That border is the most important rule in the code base, for a practical reason: **the tests link
the engine's own source files without Qt, a window or a graphics device.** The IK harness
(`tools/ikharness/`) runs the real posing loop — the application's object code, linked as the
library `posestudio_ik` — on a dumped skeleton; the check tools (`tools/*/`) compile the material
codecs, the importers, the overlay compositor, the cartoon map and the rest directly. A Qt type
that leaks into one of those files stops a test from linking, and the tests are what lets anyone
change the posing engine without breaking it. When engine code needs something Qt provides (an
image codec, a file dialog, a worker thread), the need is met one layer up, in `VulkanWindow` or a
service, and the engine is handed plain data.

Two narrower rules follow the same logic: `scene/ik/`, `scene/hair/` and the `Armature` (the
`scene/armature*` files) use the standard library and GLM only — no Vulkan either; and inside
`rendering/` only the frame orchestrator (`VulkanRenderer`, the `vulkanrenderer*` files) may
include `scene/` headers.

### The render engine is a plugin

Final renders are path traced by Cycles, which is **not linked into the application**. It is
built into a shared library, `PoseStudioCycles`, from the bridge sources in `engines/cycles/`, and
loaded on first use by `RenderEngineLibrary` from the folder `engines/cycles` beside the
executable. The whole contract is one header, `src/render/renderengineapi.h`: plain structs and
one abstract `Engine`, with no standard-library types and no exceptions crossing the boundary.
Three consequences:

- The engine is **opt-in at build time** (`-DPOSESTUDIO_WITH_CYCLES=ON`, `cmake/CyclesEngine.cmake`);
  a default build fetches nothing of it, and the application runs without it. The *Cartoon* render
  engine needs no plugin: it is the viewport's own passes drawn offscreen.
- **Any change to a struct in that header is an ABI change**: bump
  `POSESTUDIO_RENDER_API_VERSION` and rebuild the engine, the application and
  `PoseStudioRenderCheck` together.
- `engines/cycles/` is **not part of PoseStudio's own CMake project**: it is compiled inside
  Cycles's build tree, with Cycles's flags.

### The AI Enhance pass runs in a helper process

The AI Enhance pass (in the making: `docs/AI_ENHANCE_PLAN.md`) makes a render's picture more
realistic with an image model, through stable-diffusion.cpp. That runtime ends its process on an
assert or a failed allocation, so it runs in a **separate program**, `PoseStudioEnhance`, built
from `engines/enhance/` and started from the folder `engines/enhance` beside the executable. The
application talks to it in JSON lines over its standard input and output; the protocol is one
header, `src/render/enhance/enhanceprotocol.h`, read by both sides. Pictures travel as PNG files.
A run is cancelled by killing the helper, which also gives its graphics memory back.

- Like the render engine it is **opt-in at build time** (`-DPOSESTUDIO_WITH_AI_ENHANCE=ON`,
  `cmake/EnhanceEngine.cmake`), and `engines/enhance/` is a CMake project of its own, configured
  and built in a tree of its own.
- The application's side is `src/render/enhance/`: `EnhanceBackend` (the interface: a job in, a
  picture or a failure out) and `LocalEnhanceBackend` (starts the helper, keeps it and its model
  between jobs, kills it on cancel, reports a helper that dies).
- **The models are data**, not code: `engines/enhance/models/` holds a manifest per standard
  model (its files, each with a pinned URL, a SHA-256, a size and a license, and the settings it
  is run with) and the settings of each family of model a user may bring. The store
  (`enhancemodelstore`) says what this machine has — every model in ONE folder, the AI models
  folder (the application's local data folder's `AI Models` unless Preferences names another),
  laid out as a ComfyUI models folder is: the standard models downloaded into `diffusion_models`,
  `text_encoders` and `vae`, the user's own models put in `checkpoints` and `diffusion_models`,
  their LoRAs in `loras` (`EnhanceFolder` in `enhancemodels.h`) — and which
  of them can run; the helper's `probe` says what a file is — a model, a LoRA, or neither — and
  the sizes of its layers, by which the store tells which model a LoRA was made for (a run takes
  up to two LoRAs the Render window chooses, each at its weight). The downloader
  resumes a partial file and checks the SHA-256 before a file takes its name; it downloads nothing
  in a scripted run, and nothing but on the person's click.
- **The pass is a render's last step**: `EnhanceStage` (`enhancestage`) is owned by the
  `RenderSession`, which hands it every finished Cycles render; it runs the pass through the
  process's `EnhanceService` (`enhanceservice`: one store, one helper, one downloader; a job has an
  owner, and a render that starts makes room for itself — the helper's model kept where it takes
  little of the card, `enhancememory`, else the job and the helper ended), brings the result to the
  render's size and gives it the render's tone back (`exposurekeep`, a guided filter), and says
  what the window shows — the result, or the render while Compare is held. A large render is
  enhanced in overlapping tiles of the model's size (`enhancetiles`); the hands, feet and face get
  close-ups of their own from masks of their flesh (`renderparts`); every result of the render is
  kept, and Make 4 runs four seeds in a row. Nothing runs by itself: a run is asked for by the
  footer's Render AI. Save writes what is shown.
  The Render window's AI Enhance tab (the Model list over the models folder and its link; the
  LoRAs group, two slots with a weight each and the loras folder's link; the Device list; the
  options — Strength, the Seed with Random, Make 4, Enhance backdrop, the close-ups, Full
  resolution, Keep the model loaded; the prompt and the negative prompt: the model's own until they
  are changed, saved prompts, Reset), the strip of results under the picture and the footer's
  Render AI and Compare are its interface;
  `src/render/enhancedownloaddialog` is the first-use download.
- The protocol is tested in **every** build: `tools/enhance/` has a stand-in helper — the real
  helper's command loop, `engines/enhance/helperloop.cpp`, with a generation that only alters the
  picture — and three checks: `enhance-protocol-check` (the protocol and the backend),
  `enhance-model-check` (the descriptions, the store, the prober, and the downloader against an
  HTTP server of its own) and `enhance-stage-check` (the exposure keep, and the stage through the
  service with the stand-in helper). `tools/ikscripts/render/enhance.txt` runs it in the
  application over stand-in models.

### What runs on which thread

**One GUI thread does almost everything**: every widget, `VulkanWindow`, the renderer (frames are
recorded and submitted there), imports (synchronous, behind a progress dialog), every edit of the
scene, and the posing solve, which a 60 Hz `QTimer` drives while a drag is held. Because the scene
is only ever touched from that thread, nothing in `scene/` takes a lock.

The exceptions are few and each is fenced:

| Work | Where it runs | How its result comes back |
| --- | --- | --- |
| The environment (image-based lighting) bake | a `QtConcurrent` worker (`vulkanwindow_environment.cpp`) | applied on the GUI thread; a request id discards a bake that was overtaken |
| The cartoon maps | `QtConcurrent` workers (`vulkanwindow_toon.cpp`) | bound on the GUI thread as each lands |
| The backdrop picture's decode and blur | a `QtConcurrent` worker (`vulkanwindow_backdrop.cpp`) | uploaded on the GUI thread; one job at a time, a scrub's steps coalesced |
| A fitted hair's occlusion bake (and its shade on her skin) | a `QtConcurrent` worker (`vulkanwindow_hair.cpp`) | applied on the GUI thread; cancelled when the hair or its cut-outs change |
| Thumbnail decoding, folder classification | `QtConcurrent` workers (`AssetThumbnailLoader`, `AssetFolderProxyModel`) | a generation counter discards stale results |
| Waiting for the headset's next frame (VR Mode) | a `std::thread` (`vulkanwindow_vr.cpp`) | posts a call to the GUI thread, one frame at a time |
| The splat draw order in VR Mode | a `std::thread` (`scene/splatcloud_sort.cpp`) | the frame draws the last order that landed |
| A path-traced render | the engine's own threads, inside the plugin | `RenderSession` polls it from the GUI thread |
| CPU-heavy loops (bakes, decodes, sorts) | `parallelFor` (`util/parallelfor.h`): one pool of worker threads for the whole process, asleep between calls | the caller works through the loop itself and returns when it is done: a faster loop, not a background task |

**The worker pool.** `parallelFor(count, fn)` is how engine code runs a loop on several cores, and
its header states the contract. What a contributor needs of it:

- It may be called **from any thread, by several threads at once, and from inside another call's
  body** (an import on the GUI thread while a panorama bakes on a worker; a render capture that
  displaces its zones side by side, each displacement running loops of its own). The calling thread
  is always a worker of its own call and stays until every index is claimed, so a call finishes
  even if no pool thread ever joins it; the pool only makes it faster. `fn(i)` runs exactly once
  for each index, on *some* thread, and the first exception is rethrown on the caller.
- **Nothing is shut down.** The pool is never destroyed and its threads are never joined; they
  sleep until the process ends. What must not happen is a call still in flight at exit: a thread
  of your own that calls `parallelFor` must be joined before the process ends.
- **Do not start threads of your own for a loop.** Threads started per loop are what the pool
  replaced: on a busy machine a figure's import took twice as long that way.
- `POSESTUDIO_PARALLEL_SPAWN=1` runs every call the old way (its own threads, started and
  joined), the A/B for a result that differs or a hang; `POSESTUDIO_PARALLEL_TRACE=1` prints, at
  an ordinary exit, how many calls went over the pool, how many were nested, and the most callers
  at once.

### Startup order

`main()` decides the order, and the order matters because widgets read the database and the
preferences while they are constructed:

1. `ConsoleAttach::attach()` (Windows: a windowed program's text output reaches the terminal it
   was started from), then `QApplication` and the application name — the per-user data folder is
   derived from that name — and right after it `AppLog::start()`: the session's log file and the
   crash handlers, before anything that could fail (`src/diagnostics/`).
2. `AppTheme::install()` — the Fusion style and the stylesheets, before the first widget exists.
3. `initializeDatabase()` and `PreferencesManager::instance().loadFromDatabase()`. **A new
   service that a widget reads in its constructor is initialized here**, not lazily.
4. The main window, `DocumentActions`, `MenuManager::setupMenus()`, the `ViewportWidget`, the
   eight tabs, and the signal connections between them.
5. `show()`; the files named on the command line (each opened as a double-click in a library tab
   would open it, through `AssetManagerWidget::openWithinApp`); the install ping and the update
   check, a few seconds in.

The Vulkan device and the renderer are built later still, on the viewport window's first expose;
anything asked of the viewport before then (an import, a shade mode, a lighting dial) is remembered
and applied when the renderer exists.

## 2. The source tree

Every source file starts with the licence notice and then a comment saying what the file is; the
tables below name the files a newcomer most often needs and leave the rest to those comments. A
name written `thing.{h,cpp}` is the header and its implementation.

### `src/` outside the viewport

Only `main.cpp` (wiring, see above) and `constants.h` (shared UI dimensions, colors, timings and
the preference keys, `Constants::PREF_*`) sit at the root.

**`src/core/` — services with no window.** Qt only; it includes nothing else of the project but
`constants.h`, and everything else may include it.

| Files | What they are |
| --- | --- |
| `database.{h,cpp}` | The settings database (SQLite, in the per-user data folder): `initializeDatabase()`, the one shared connection `appDatabase()`, the schema `resources/database/initialize.sql` and the additive migrations (`ensureSchemaCurrent`). |
| `assetlibraries.{h,cpp}` | `AssetLibraries`: the one reader and writer of the table of library folders. No other file types that SQL. |
| `preferencesmanager.{h,cpp}` | `PreferencesManager`: the stored settings, read once into memory at startup; GUI thread only. |
| `librarypaths.{h,cpp}`, `builtinlibrary.{h,cpp}`, `figurecontentroots.{h,cpp}` | Where content lives: the user's library, the built-in library that ships with the application, the figure content folders the user configured. |
| `importformats.h` | `ImportFormats`: which file extension takes which route (`routeOf`). A format is added here once. |
| `runmode.h` | `RunMode`: whether a person or a script drives this run (`scripted()`, `probing()`, `isolated()`). |
| `pathrules.h`, `filedialogs.{h,cpp}`, `hiddennames.h` | One definition each of "the same path", the open and save dialogs, and which names a library browser hides. |
| `recentprojects.{h,cpp}` | `RecentProjects`: the projects saved and opened lately, most recent first (`PREF_RECENT_PROJECTS`), read by File → Open Recent. |
| `installping.{h,cpp}`, `updatecheck.{h,cpp}` | Two of the users of the network (the others: the AI Enhance model download, and the error reports of `src/diagnostics/`). |
| `selectionsettings.{h,cpp}`, `vrsettings.{h,cpp}` | The stored half of two preference pages. |

**`src/diagnostics/` — what went on, and what went wrong.** Started first thing in `main()`, and built so that
any layer may use it. The file comment of each header is its design.

| File | What it holds |
| --- | --- |
| `perflog.{h,cpp}` | `PerfLog` (std only): `PerfLog::Scope scope("import.figure");` times an operation, `record()` files a time measured elsewhere, `frame()` one viewport frame. The figures go to the log and into an error report; the operations RUNNING are what a crash or a hang was in the middle of. A name is a string literal, `area.what`. |
| `applog.{h,cpp}` | `AppLog`: the session's log file under the per-user local data folder (the last ten kept), Qt's message handler, the standard streams sent into the file where they lead nowhere, the marker a session that did not end leaves behind. A scripted or probing run writes none. |
| `diagplatform.h`, `diagplatform_win.cpp`, `diagplatform_posix.cpp` | The crash handlers and what is asked of the operating system (memory in use, whether a process lives). ONE file a platform, chosen by CMake — no `#if` in the callers. |
| `systeminfo.{h,cpp}` | `SystemInfo`: the computer and the session as facts and numbers — what an error report says about them, and nothing else. The viewport hands it the graphics card (`setGpu`), `main.cpp` the scene's counts (`setSceneProvider`). |
| `reportscrub.{h,cpp}` | `ReportScrub` (QtCore only, tested by `error-report-check`): what is taken OUT of every text before it may leave the computer — paths, the account's and the computer's names, e-mail addresses — and the fingerprint that groups reports of one problem. |
| `errorreporter.{h,cpp}` | `ErrorReporter`: `report(kind, category, message, detail)` from any thread; the user's consent (asked once), the queue on disk, the signed POST, the limits, the hang watchdog, the earlier session's crash read at the next start. A `qCritical` is reported by itself. |

A new failure the user should not have to describe is ONE call: `ErrorReporter::report(ErrorReporter::Kind::Failure,
QStringLiteral("area.what"), message)`. Whatever is added to a report is added in `systeminfo` and listed in the
manual's Privacy and Updates page, in the Preferences page's text and in `server/errors/report.php` together.

**`src/shell/` — the application's chrome.**

| Files | What they are |
| --- | --- |
| `menumanager.{h,cpp}` | `MenuManager`: the menu bar (File, Edit, Create, View, Render, Help), one `build…Menu` function a menu; opens the Preferences dialog and the Render window. |
| `documentactions.{h,cpp}` | `DocumentActions`: the scene as a document — File → New / Open / Save, the unsaved-changes question, the window title, the relaunch that keeps the scene. |
| `recentprojectsmenu.{h,cpp}` | `RecentProjectsMenu`: File → Open Recent, rebuilt from `RecentProjects` each time it opens. |
| `apptheme.{h,cpp}`, `appproxystyle.h` | `AppTheme::install`: the Fusion style, the stylesheet cascade (`resources/styles/*.qss`), the menus' shadows. All theming is here, none in widget constructors. |
| `splashoverlay.{h,cpp}`, `consoleattach.{h,cpp}`, `devlevers.{h,cpp}` | The boot splash; a windowed program's console output on Windows; the developer levers that picture a window and exit. |

**`src/assets/` — the library browsers.** `AssetManagerWidget` (several `.cpp` files, mapped in
`assetmanagerwidget.h`) is the tree over the thumbnail grid; what it browses is an
`AssetManagerScope`. Beneath it, each in its own file: `AssetScan` (the file system: what counts
as an asset and its thumbnail), `AssetDb` (the Favorites and their folders — `AssetCollections` in the
database and "collections" in the code, shown under the Favorites row —, every SQL statement of the
module), the asset store (`assetstore`, `assetfileops`, `assetpackage`: a saved asset's textures
beside it, rename / move / delete, `.zip` packages), `AssetScriptLink` (a content library's script
read as the link it is, never run), and the tree and grid's delegates, drag controller and
thumbnail loader. `assetpaths.h` and `assetnodeids.h` hold the module's shared vocabulary.

**`src/outliner/` — the Scene panel**, the tree above the side tabs (`main.cpp` puts it in a
vertical splitter with them). `ScenePanel` (`scenepanel.{h,cpp}`) mirrors the scene's OUTLINE —
`ViewportWidget::outlineView()`: the collections, and every model, light and camera with the
collection it is filed in, its order there and its two visibility switches — and asks the viewport
for every change (`selectOutlineItem`, `addOutlineCollection`, `renameOutlineItem`,
`setOutlineHidden` / `setOutlineHiddenOf`, `arrangeOutline`, `deleteOutlineItem` / `deleteOutlineItems`,
`selectOutlineBones`, `clearOutlineSelection`); it keeps no scene state of its own, only
which rows are open, how they are sorted, and WHICH ROWS ARE SELECTED: several may be (Ctrl and
Shift clicks, by the panel's own rules — `SceneTree::selectionCommand` leaves a mouse click to
`ScenePanel::pressSelect` / `releaseSelect`), the scene follows the PRIMARY one, and several bone
rows of one figure are her joint group (`OutlineSelection::group`). The collections are the tree's top level, all side by side (they are FLAT: no collection holds
another). The tree paints its own rows (the kind's icon, the
name, the eye and the picture: `sceneicons.{h,cpp}` draws them, no image files), makes a row's
DRAG ITSELF in its own mouse handlers — never Qt's drag and drop, whose operating-system drag
loop no test can drive and which delivered no drop in this window; a drop becomes one
`arrangeOutline` call, and the test slots `dragRowOnto` / `dragRowAbove` / `dragRowBelow` send
the same mouse events a real mouse does — and builds a figure's bone rows
when her row is first opened. The data and its rules are Qt-free, in
`src/viewport/scene/sceneoutline.h`; the window's side is `vulkanwindow_outline.cpp`.

**`src/properties/` — the property tabs**, one class each: `PropertiesPanel` (the Properties tab:
a heading and a stack of pages — `ObjectPanel`, a figure's or an object's Transform and Dimensions,
`JointPanel`, a joint's dials, `LightsPanel` and `CameraPanel` — picked by what is selected), `MaterialPanel`
(several `.cpp` files, with `MaterialList` for its list of the object's materials — their selection and
eyes — and `OverlayStack` for its overlays), `SoftBodyPanel`, `EnvironmentPanel`
(with `HdriSelector`), and for the Render window `ToonPanel` (its
Cartoon tab) and `PostPanel` (its Post Processing tab). They are built from shared
parts — `propertyrows.{h,cpp}` (the scroll column, groups, scrub rows, restore buttons, the label
column, collapsible groups whose folds are remembered — `FoldMemory`), `colorswatch.{h,cpp}` (the
color row and its dialog), `editbracket.h` (one undo entry a gesture) — and talk to the engine only
through `ViewportWidget`. Lengths are shown and typed through `scene/lengthunits.h` (Metric,
Imperial, PoseStudio Units), on a `DragNumberBox` given a display formatter and an input parser.

**`src/preferences/`** — `PreferencesDialog` and one `PreferencesPanel` subclass a page.
**`src/help/`** — `HelpWindow` and `HelpManual` (the manual: Markdown from `docs/manual/`, embedded
in the executable), `WhatsNewDialog`, `LicenseNotice`, `SupportDialog` (Help → Support: the
ways to get help). **`src/widgets/`** — the two standard
controls: `DragNumberBox` (every bounded number: a scrub field) and `MenuPickerButton` (every
dropdown: a button that opens a real `QMenu`); and three the Environment tab's color backdrop
brought: `SegmentedButtons` (a row of choices, one checked), `GradientBar` (a two-color gradient
with a handle for each color) and `AngleDial` (a direction, dragged round a circle).

**`src/render/` — the production render.** `renderengineapi.h` (the plugin contract),
`RenderEngineLibrary` (finds and loads the plugin), `RenderSession` (one render: starts the
engine on a captured scene, polls it, keeps and saves the picture),
`SplatComposite` (a render laid into a Gaussian splat capture), and `renderscene.h` (the scene
description a session holds alive for the engine). THE RENDER WINDOW is a shell over its parts:
`RenderWindow` (`renderwindow.cpp`: the layout, the footer, what a click on Render starts for the
tab in front, save / copy, the keys; `renderwindow_status.cpp`: the status line, the title, the
Render button's state, Compare; `renderwindow_results.cpp`: the strip of the AI Enhance pass's
results under the picture, and Make 4; `renderwindow_detail.h`: small helpers), the picture
area `RenderImageView` (fit, zoom, pan; how a reduced picture is drawn), and one class a settings
tab, each a `RenderTabPage` (`rendertabpage.h`: a scroll column with one label column) —
`CyclesPanel` (samples, device, denoise, size, transparency; it also owns the engine's device
list) and `EnhancePanel`, which is five files: `enhancepanel.cpp` (construction, the options, the
settings it hands the stage), `enhancepanel_models.cpp` (the Model list, the folder links, the
download), `enhancepanel_device.cpp` (the Device list and the memory check),
`enhancepanel_loras.cpp` (the two LoRA slots) and `enhancepanel_prompts.cpp` (the prompt boxes
and the saved prompts), over `enhancepanel_detail.h`; the Cartoon tab is
`ToonPanel` and the Post Processing tab `PostPanel`, both in `src/properties/`; and the PERFORMANCE tab ("monitor" in the code) is
`MonitorPanel` (`monitorpanel.{h,cpp}`: it draws, and reads nothing itself) over
`src/render/monitor/` — `ResourceSampler` (a reading a second on a thread of its own, the last
half hour kept, with a mark where each render or AI pass began and ended — the graphs show
the time since the last one began, `resourceSpanShown` in `resourcesample.h`; the window starts it when it is shown or anything renders and stops it
otherwise), the platform's `ResourceReader` (`resourcereader_win.cpp`: the system's counters —
the cards', the processor's power meter, the disks' — and the cards' list, or `resourcereader_proc.cpp`: `/proc` — the BUILD lists one of them, no
`#if`), `NvmlReader` (an NVIDIA card's temperature and power, by its driver's library loaded
at run time and asked only while the card is in use: asking wakes a laptop's sleeping card),
`resourcecounters` (the rules the readers apply, std only, what `monitor-check` holds) and
`ResourceGraph` (one painted graph: no chart library). The footer is hidden while that tab is
in front. `renderprefs.h` is the window's stored settings read and
written one way. A panel says "my settings changed" with a signal; the window builds a KEY of
everything a render of each kind would read (`cyclesKey`, `cartoonKey`, `enhanceKey` — the
scene's render stamp and the panels' settings) and compares it with the key the picture shown was
made at, which is how the Render button knows it has nothing new to make. `src/render/enhance/` is the AI Enhance pass's
application side: the protocol header shared with the helper, the backend interface and the local
backend that runs the helper, and the models — their descriptions (`enhancemodels`), the store of
what this machine has (`enhancemodelstore`), the prober that asks a helper what a model file is,
and the downloader of the standard model — and the pass as a render's last step: the process's
service (`enhanceservice`), one render's stage (`enhancestage`), the exposure keep
(`exposurekeep`), the tiles of a large render (`enhancetiles`) and the fit to a device's memory
(`enhancememory`) — and the two Civitai pages the AI Enhance tab opens in the browser, the models it
can run and the LoRAs for the model chosen (`civitailinks`). The first-use download's dialog is
`src/render/enhancedownloaddialog`.

### `src/viewport/` — the Qt-facing layer

| Files | What they are |
| --- | --- |
| `viewportwidget.{h,cpp}` | `ViewportWidget`: the facade. Owns the `QVulkanInstance`, embeds the window, degrades to a message when Vulkan is missing. Every panel and menu calls this class and nothing behind it. |
| `vulkanwindow.h`, `vulkanwindow*.cpp` | `VulkanWindow`: creates the device and renderer on first expose, pumps frames, and owns every interaction state machine — camera, the posing drag and its 60 Hz tick, undo, the side tabs' edits, project files, renders, VR. One class; the header maps its files. |
| `viewportstrip.{h,cpp}`, `jointmodebadge.{h,cpp}`, `jointmodalinput.{h,cpp}` | The control strip in the viewport's corner and the "turn a joint with the mouse" mode. |
| `modelimportservice`, `figureimportservice`, `riggedimportservice`, `splatimportservice` | The four import routes: reader → progress dialog → upload. `importprogress.{h,cpp}` is their shared dialog and failure box. |
| `texturedecode.{h,cpp}` | The decode layer: a model's texture sources (files or embedded bytes) decoded with Qt's image codecs, once per unique source, into plain pixel buffers. |
| `environmentsource.{h,cpp}` | A panorama (`.hdr` / `.exr`) decoded for the lighting bake. |
| `radiancefile.h` (in `stb_impl.cpp`) | A Radiance `.hdr` read as the render engine (OpenImageIO) reads it: stb_image's half step taken back off, exactly. |
| `ikscript.h`, `vulkanwindow_script*.cpp`, `viewportwidget_testhooks.cpp` | The scripted in-app test (`POSESTUDIO_IK_SCRIPT`): see `tools/ikscripts/README.md`. |
| `rendersnapshot.h`, `projectstate.{h,cpp}` | The scene frozen for a render engine; the open document's path and unsaved flag. |

### `src/viewport/` — the Qt-free core

**`rendering/` — Vulkan.** No Qt, and (but for `VulkanRenderer`) no knowledge of the scene.

| Files | What they are |
| --- | --- |
| `vulkancontext`, `vulkanswapchain` | The device layer (instance handle, device, queues, allocator, the pipeline cache) and everything tied to the window's size. |
| `vulkanrenderer.h`, `vulkanrenderer*.cpp` | `VulkanRenderer`: the frame — acquire, record, submit, present — and the frame graph (`recordCommandBuffer`); VR Mode's stereo frame; the offscreen pictures. |
| `hdrtarget`, `shadowmap`, `outlinemask`, `postprocess`, `toonlines`, `depthresolve`, `tracedview`, `iblmaps` | The render targets and the passes over them: the HDR scene target, the key light's shadow map, the selection outline's mask, the post chain (subsurface blur, bloom, composite), the cartoon lines, VR's depth resolve, the path-traced picture, the lighting maps. |
| `vulkanpipeline`, `renderpassbuilder`, `fullscreenpass.h`, `descriptorutil.h`, `samplercache`, `shaderlibrary` | Builders: one pipeline from a small `PipelineConfig`, render passes, a fullscreen pass, descriptor sets, shared samplers, SPIR-V by name. |
| `vulkanhandles.h`, `vulkanbuffer`, `vulkanimage`, `attachmentimage`, `vulkancommands`, `vulkancommon.h` | RAII owners of every device handle, buffers, textures, render-target images, one-shot uploads, `VK_CHECK`. |

**`scene/` — what is drawn and posed.** No Qt.

| Group | Files | What they are |
| --- | --- | --- |
| The scene | `scene.h`, `scene*.cpp`, `scenepipelines`, `cameraubo`, `camera`, `grid`, `lineoverlay`, `shadowpass`, `outlinepass` | `Scene` owns the models, the lights, the selection and the record sequence of a frame; `ScenePipelines` the shared layouts and the mesh pipelines; `CameraUbo` the per-frame uniform block. |
| A model | `model.h`, `model*.cpp`, `mesh`, `correctiveset`, `groundsampler`, `splatcloud*`, `textureuploadcache` | `Model` is one imported file: its `Mesh`es (one a material zone), its `Armature`, its pose correctives, its surface on the CPU for picking and grounding — or a `SplatCloud`. |
| The skeleton | `armature.h`, `armature*.cpp`, `armaturetypes.h`, `armaturesoftbody.h` | `Armature`: the pose, forward kinematics, dials, pins, the whole IK drag, the soft body. Standard library and GLM only. |
| Materials | `materialparams`, `materialoverlay`, `overlaycompositor`, `materialjson`, `materialfile`, `materialxfile`, `shaderpresetfile`, `materialpresetfile`, `importedmaterial`, `materialball`, `meshdisplace` | The one canonical material (`MaterialParams`) and everything that reads, writes, layers or pictures it. |
| Lighting | `lightingsettings.h`, `scenelight.h`, `colortemperature.h`, `environment` | The environment dials, the light objects (each a gel and a color temperature: `lightEmission`), the CPU bake of a panorama into lighting maps. |
| The outline | `sceneoutline.h` (and `vulkanwindow_outline.cpp` one folder up, `src/outliner/` for the panel) | What the Scene panel shows. The scene's COLLECTIONS (`OutlineCollection`: an id, a name, an order, three switches; FLAT — none holds another; id 0 is the first one, always there and always first) are a list the window keeps (`DeferredSceneState::collections`); every object carries its own `OutlineSlot` — the collection it is filed in, its order there, hidden in the viewport, hidden in a render, not selectable by a click — on the `Model`, the `SceneLight` or the `SceneCamera`, so nothing has to be kept in step when an object goes. One order sequence among the collections, and one a collection for its objects. Hidden, all told, is the object's own switch or that of its collection (`slotHidden`; a fitted hair also with its figure): the window works it out and hands each `Model` the result (`Model::setHidden` — drawn in no pass, casting nothing, picked by nothing; a render's capture reads the render switch), and the scene's light list carries each light's switches as the effective ones (`lightsAsShown`: the viewport's light loop passes over a light hidden by its eye, a render's capture over one left out of renders). UNSELECTABLE (`slotUnselectable`, `Model::setUnselectable` → `unpickable()`) is the third switch: every pick of the viewport — the model pick, the joint pick and its hover, a light's and a camera's marker — passes over such an object to what is behind it, while its row still selects it. A figure's BONE ROWS start at her hips (`OutlineBone::listed`: the figure node above them is not a row) and a row selects that very bone (`Armature::selectBoneExact`), the face rig's and a hand's small bones included, which a click maps to the head or the hand. `sanitizeCollections` / `soundSlot` make a list read from a file sound; `outline-check` holds the rules. An edit is one undo entry of the kind `Outline` (the collections and every slot and name), and a project writes `collections` and an `outline` object per figure, hair, light and camera. |
| Deleting a model | `parkedmodels.h`, `vulkanwindow_models.cpp` (one folder up) | A DELETE IS AN UNDO STEP. `deleteModel` takes the model — a figure with the pieces attached to her — out of the scene ALIVE (`Scene::takeModels`, behind the renderer's device wait) and its undo entry (`UndoEntry::Kind::Models`) holds it in a `ParkedModels` shared with the entry it turns into on undo and redo: where each stood, the cameras' aim targets, the selection. `putBackModels` puts them back at their indices, so every older entry of the history — which names models by index — is right again once the delete is undone, and nothing is re-indexed; only `eraseModel` (a model gone for good: a hair replaced, the budget's trim) re-indexes. A parked model keeps its device buffers, so `trimParkedHistory` lets the OLDEST parked deletes go past `POSESTUDIO_PARKED_MODELS_MB` (2048; the latest is always kept), and File → New, Open and the renderer's teardown release them all. `POSESTUDIO_DELETE_FOR_GOOD=1` is the delete as it was. |
| The hover highlight | `scene/armatureboneclass.cpp` (`Armature::hoveredWith`), `scene/sceneposing.cpp` (`hoverJointAt`), `shaders/mesh.vert` / `mesh.frag`, `rendering/selectionstyle.h` (and `vulkanwindow_pose.cpp` / `_input.cpp` one folder up) | THE PART A CLICK WOULD TAKE, lit under the pointer. The window asks the click's own joint pick (`Scene::pickBoneAt`, then `posingBone`: a face bone is the head, a carpal the hand) no more than every 30 ms, never while a button is held, over a marker, in VR or in a scripted run, and sets ONE hovered joint on one figure. It reaches the shader beside the selection: the joint buffer's second half carries a hover flag per joint (`.z`; entry 0's `.w` says whether any is set), `mesh.vert` sums the vertex's weights on those joints into `vSelect.y` (`.x` is the selection's), and `mesh.frag` lays a VEIL of the camera block's `hover` color (its last vec4) over the part — not a brightening, so it shows on white untextured modes too — only as far as the hover outweighs the selection. A clean frame (a Cartoon render) draws none. |
| Made objects | `primitives` (and `vulkanwindow_create.cpp` one folder up) | THE CREATE MENU's objects that are made, not imported. `makePrimitive(kind)` returns the `ModelData` of one of ten shapes (cube, wedge, UV sphere, cylinder, cone, torus, capsule, plane, two cycloramas: metres, standing on the floor at the origin, normals out, triangles wound to match, v down) and the window hands it to the import's own second half (`ModelImportService::uploadModelData`), so a primitive is a static model like any other. What tells it apart is its SOURCE — `primitive:<key>`, or `null:` for a NULL (`Model::NullObject`: a model with a transform and nothing to draw, a marker in the line overlay, picked by its box) — which a project writes as a file's path and re-creates from (`isGeneratedSource`, `VulkanWindow::createFromSource`). Two `ModelData` flags came with them: `backdrop` (a cyclorama: left out of the shadow map's fit and of the framing bounds while the scene holds anything else) and `floorLift` (a plane's and a cyclorama's floor lies 2 mm over the grid's plane, and the Ground button rests it there). Made at the origin, selected, not undoable (as an import is not; deleting one is: below). `primitive-check` holds every shape to its promises. |
| Views and cameras | `camera`, `scenecamera.h`, `headlamp.h`, `cameralook`, `colorlut` (and `viewpreset.h`, `vulkanwindow_camera.cpp`, `vulkanwindow_cameras.cpp` one folder up) | `Camera` is the one orbit camera the viewport draws through: a framing (target, angles, distance, roll), a projection, a lens. `SceneCamera` is a camera the USER placed — a real camera's body, lens and settings as plain data, and what the numbers mean. `CameraLook` is what is done to the finished picture — the camera's share (its white balance, a fisheye's bend) and the SCENE's post processing (`postsettings.h`, `PostSettings`: color adjustments, a color LUT and three tints, the lens effects, bloom and halation, sharpening / clarity / texture / dehaze, film grain — every number one row of `kPostFields`, every color one of `kPostColors`; one set for the scene, edited on the Render window's Post Processing tab, `PostPanel` in `src/properties/`, and held by the window in `vulkanwindow_post.cpp`; `colorlut` reads a `.cube` table and caches it by its file) — drawn by `composite.frag` and `PostProcess`'s bloom, glow and detail passes in a Cartoon render (the composite's first set is the picture's sources and its 128-byte push block the lens; its SECOND set is the finish: a dynamic uniform block of the grade's numbers and the halation, detail and LUT textures), and by `applyCameraLook` and `bloomOfSource`, their twins on the processor, on a Cycles render. The post processing is the RENDERED picture's: the viewport's composite is handed the camera's share with the post processing at its defaults (`VulkanWindow::pushCameraLook`; a render's look is `renderLook()`), and the scripts' `postpreview on` lets it show the scene's, so its effects can be read off viewport shots. THE TWO MUST AGREE: a setting added to one is added to the other, and `render/post.txt` reads both at the same places. `RenderSession` keeps the render as it was before the look, so a finished render takes a changed look with no new render (`relook`), and the Post Processing tab's Compare shows it without the post processing (`unprocessedImage`; a Cartoon render's is drawn beside it, `CartoonPicture::unprocessed`). `headlamp.h` is what a scene camera's HEADLAMP comes to for the scene as it stands (`headlampOf`: Automatic lights where the scene has no light of its own): the window hands it to the `Scene`, whose camera block carries it as the first light of the PBR mode's light loop (or, in its NPR / Cel-Shade Mode, as the cartoon's key direction), and a render's capture hands it to the engine as a sun with a specular and a shadow share (the render interface's `Light::specular` / `shadow`; the Cycles bridge splits such a light into up to four). The window keeps a framing for each of its seven own views (Perspective and six flat ones, each left and come back to as it was) and puts the view or the scene camera being looked through onto the `Camera`; navigating through a scene camera writes back to it, and a camera KEPT AIMED is re-aimed at its target (a model and a joint by name) once a frame, before the Rendered mode reads the scene (`VulkanWindow::syncKeptAims`). `cameraDepthOfFieldLimits` is the depth of field's near and far limit, which the camera's marker draws. |
| The picture backdrop | `backdropimage`, `backdroplayer` | A photograph behind the figure (the Backdrop Mode `Image`): where it lies in the frame, its adjustments and blur — one arithmetic for the viewport and a render's plate — and the pipeline that draws it first in the scene pass, the floor shadow on it (`shaders/backdropimage.*`, `shaders/include/ground_shadow.glsl`, shared with the grid). |
| The cartoon renderer | `toonsettings`, `toonmap*`, `zoneclass` | Its settings, the cartoon map (a texture redrawn in flat areas), what each material zone is to it. |
| Soft body at import | `softbodyfields`, `foldcontact*`, `cpuskinning.h` | The per-vertex delta fields baked when a figure is imported. |
| Documents | `projectfile`, `posefile`, `textfile.h` | The `.pss` project and the `.pose` file: Qt-free text codecs, saved atomically. |
| For a render engine | `renderexport`, `modelbake.cpp`, `posedmesh.h`, `uvtransform.h` | The scene's vocabulary translated to the plugin's, and the vertex stage run on the CPU. |
| Shared tables | `shademode.h`, `vertexlayout.h`, `jointtransform.h` | The shade-mode table behind the shading picker; how the pipelines read a `Vertex`; what the Properties tab shows of a joint or a figure. |

**`scene/ik/` — the full-body IK.** Standard library and GLM only. `jointsolver.{h,cpp}` is the
solver (`JointSolver`: a regularized least-squares solve directly on the joints' Euler channels);
`ikrig.h` and the `ikrig*.cpp` files are the rig (`IkRig`: everything about a drag that is
policy — what is planted, when a foot steps, when the figure lifts off, the body's collision
volumes); `rigroles*` and `rigconformer` are the rig standard (what each bone *is*, by structure —
`docs/RIG_STANDARD.md`); `balancecontroller`, `skeletongraph`, `bodyvolume.h`, `bodymesh`,
`ikmath`, `namerules`, `cursorfilter.h` are their parts. Self-collision is two things side by
side: the BODY VOLUMES (`bodyvolume.h`, `ikrigvolumes.cpp`: tapered capsules — an arm out of the
torso, a leg out of the other leg) and THE SKIN SHELL (`skinshell.{h,cpp}`: per bone a
signed-distance field of the figure's own skin and a set of probes on it, built once per figure;
`ikrigskin.cpp`: which parts are asked about which, the contacts a pose has, and the drag
target's walk round what is in its way) for the pairs capsules cannot serve, or serve too
loosely — hands, feet, an arm against a leg, a leg that is being moved against the other
leg, limbs pinned to each other. Tuning constants live in
`ik/ikrig_constants.h` and `scene/armatureiksolvetuning.h`, each with its reason.

**`scene/hair/` — the hair.** Standard library and GLM only, part of `posestudio_ik`. A figure's
hair cards — or a VRM avatar's own spring-bone chains — become GUIDE CHAINS: short hair rides the
head, long hair hangs from it, swings and lies on the body and the floor, in place of the skin
weights the file gave them. `hair.h` is
the folder's map (its files, the model in words, what is built and what moves). `hairbuild.h`
is what is built at import (`buildGuides`: the cards read in `haircards.cpp`; the locks, a guide
per lock and each vertex's binding in `hairbuild.cpp`; a file's own chains of bones made into
guides in `hairchains.cpp`; BRAIDS, each one rope with a guide of its own — told by a hairstyle's
own chain of bones down a thin tube in `hairropes.cpp`, or read from their shape in
`hairbraids.cpp`, which also hangs what RIDES the hair (beads, ties, tufts) on the guide it sits
by; what they share in `hairbuild_detail.h`); `hairsim.h` is what moves (`hair::Sim`: its life and a tick in
`hairsim.cpp`, one substep in its stages in `hairsubstep.cpp`, the chain's frames and the hair
joints in `hairframes.cpp`, every constant of the motion with its reason in `hairsim_detail.h`);
`hairround.h` is what is DRAWN (`roundCards`: a card cut finer along its length where it turns,
on the curve through its own points, before the build).
Outside the folder the Model's side is `scene/modelhair.{h,cpp}` (which zones are card hair or
hang from the file's chains, the build at import, each hair vertex bound to the hair's own joints) and the Armature's
three files over `armaturehair_detail.h`: `scene/armaturehair.cpp` (the life: the guides taken in,
the soft body's tick that moves them, the hair joints after the bones), `armaturehaircollide.cpp`
(the collision against the figure's own skin and the floor) and `armaturehairtrace.cpp` (the traces
and the scripts' measures). Its check, `hair-check`, hashes
everything the builder makes and the motion tick by tick (`PoseStudioHairCheck --digest`): a
reorganization of this code leaves the hash as it was.
A HAIR PRESET — a hairstyle made to be fitted onto a figure, a `.duf` — is fitted as a model of
its OWN, ATTACHED to the figure: her import keeps what a wearable needs of her (`FigureFitBasis`:
her cage and morph deltas for the followers' projection, her skeleton in her order, her scale and
her floor shift — `FigureData::fitBasis` → `ModelData::fitBasis` → `Model::fitBasis()`), the hair
is loaded against it (`FigureImporter::loadWearable`, every fitted figure node of the preset found
by `fittedFigureNodes` in `import/figure/figurescope`) into a `FigureData` whose skeleton is hers,
converted in her units and at her place (`toModelData`'s `fitTo`), and added by
`FigureImportService::attachInto` → `Scene::addModel(data, attachTo)`: the new model's armature
FOLLOWS hers (`Armature::follow` — her pose copied onto it before every skinning, its hair ticked
and settled with hers), it is no figure (`Model::isFigure()` is false; `isAttached()`,
`attachedTo()`, `Scene::attachmentsOf` / `attachedToIndex`), a click on it selects it
(`VulkanWindow::selectAttachmentAtClick`, after a plain press on her joint is released as a click:
the joint pick sees through it) and its masked cards are drawn into the selection outline by
`outlinecutout.frag`. The window's side is `vulkanwindow_hair.cpp` (`fitHairFile`,
`removeHairFrom`, `removeAttachment`, `setAttachments`: one undo entry of the kind `Attachments`
each — what she wore, each piece's file and material edits), and a project names what each figure
wears (`ProjectFigure::attachments`, each with its material edits). A follower or a wearable is subdivided as its own
file declares (`declaredSubdivisionLevels` in `figureimporter.cpp`): most card hair is a plain
polygon mesh and is used as it was modelled.

**`import/` — the file readers.** No Qt; a reader never decodes an image.

| Files | What they are |
| --- | --- |
| `modeldata.h`, `vertex.h`, `decodedimage.h` | The format-neutral result every reader produces: `ModelData` (meshes, materials, texture sources, bones) and the `Vertex` layout. |
| `meshimporter.h`, `importerregistry`, `obj/` | The static-mesh interface (`MeshImporter`), its registry, and the OBJ reader. |
| `figure/` | The native figure reader (`.duf` / `.dsf`): documents, URIs, geometry, UVs, materials, skeleton, skin, morphs, correctives, subdivision, followers and the wearables fitted onto a figure (each subdivided as its own file declares). `figureimporter.{h,cpp}` orchestrates; `figuremodel` turns its `FigureData` into `ModelData`. Linked by tools as the library `posestudio_figureimport`. |
| `fbx/`, `gltf/`, `usd/`, `rigged/` | The rigged-character readers (ufbx, cgltf, LightUSD) and what they share (`riggedimport`, `riggedskeleton`). |
| `splat/` | Gaussian splat scenes (`.ply` / `.splat` / `.spz`). |
| `texturefinder`, `meshrepair`, `materialfill.h`, `specgloss`, `smoothnormals`, `aobaker`, `tangentgen`, `texturegutters` | What several readers or the shared import pipeline need: finding a texture file, repairing a mesh, converting a specular / glossiness material, smoothing by angle, the occlusion bake, tangents, the gutter fill. |

**`util/`** — small headers that belong to no layer (see section 5). **`vr/`** — VR Mode over
OpenXR: `OpenXrSystem` (the runtime and headset found at startup), `OpenXrSession`, the
controllers, the eye math. **`shaders/`** — the GLSL sources, compiled to SPIR-V by the build;
`shaders/include/*.glsl` is the GLSL shared between stages (the camera block, skinning, the
material block, the lighting and cartoon helpers), so that two shaders that must agree include
one definition.

### Outside `src/`

| Folder | What it holds |
| --- | --- |
| `engines/cycles/` | The render plugin's bridge: `cyclesengine.cpp` (the `Engine` implementation), `scenebuilder` (the scene description → Cycles's scene), `memoryimage`. Compiled inside Cycles's build tree. |
| `engines/enhance/` | The AI Enhance helper: `enhancehelper.cpp` (its `main`, over stable-diffusion.cpp), `helperloop` (the protocol's command loop and picture files, shared with the stand-in helper of `tools/enhance/`), `modelfile` (what a model file holds, read from its header), its own `CMakeLists.txt` — a project of its own — and `models/`, the models as data: a manifest per standard model and the settings of each family, mirrored beside the helper. |
| `cmake/` | The build in modules: `CompilerSettings.cmake` (how own code is compiled), `Dependencies.cmake` (everything fetched, pinned), `Shaders.cmake` (the shader list and rules), `Tools.cmake` (the test tools and CTest), `CyclesEngine.cmake` (the opt-in engine), `EnhanceEngine.cmake` (the opt-in AI Enhance helper). |
| `tools/` | The tests and their generators — nothing here ships. Check tools, the IK harness, the in-app scripts, the manual's checker. `tools/README.md` is the guide. |
| `resources/` | `styles/*.qss` (the theme, one module a part of the UI), `icons/`, `database/initialize.sql` (the schema), and `assets/` — the stock content, installed as the built-in library. |
| `docs/` | This file, `docs/manual/` (the user manual's pages and `manual.json`, its contents), `RIG_STANDARD.md`, `RELEASING.md`, `INSTALL.md`. |
| `packaging/`, `.github/workflows/` | The Windows installer script, the third-party licence texts that ship, and the release pipeline. |
| `server/ping/` | The server side of the anonymous install ping. |
| `server/errors/` | The server side of the error reports: `report.php` receives them, `errors.php` shows them to the developers (HTML, and JSON for `tools/errors/errors.py`), `schema.sql` the tables. `server/errors/README.md` is its guide. |

## 3. Classes that span several files

The project's convention for a class too large for one file is **one class, one header, several
translation units split by concern** — never a second class invented to make files smaller. The
header is the contract: its file comment maps the `.cpp` files, and its private section is grouped
under a banner for each file. A header named `<name>_detail.h` is private to one such group of
files (shared constants and helpers); nothing else includes it.

When you add a function to one of these classes, **read the map in the header and put the function
in the file whose concern it is, with its declaration under that file's banner.**

| Class | Its files | Where the map is | Notes for an addition |
| --- | --- | --- | --- |
| `VulkanWindow` | `vulkanwindow.cpp` (lifecycle) and `vulkanwindow_<concern>.cpp`: `_input`, `_camera`, `_cameras`, `_ik`, `_pose`, `_undo`, `_project`, `_environment`, `_materials`, `_materialfile`, `_materialpreset`, `_lights`, `_backdrop`, `_hair`, `_render`, `_traced`, `_toon`, `_post`, `_vr`, `_bench`, `_script*` | the file comment of `vulkanwindow.h` | Input handlers only *route*; the gesture lives in the concern's file. A script command or metric that drives a single feature is defined in that feature's file. |
| `Armature` | `armature.cpp` and `armature<part>.cpp` — structure, selection, the joined pins and their movable pin points (`armaturejoinedpins.cpp`), dials, the IK drag's lifecycle (`armatureik.cpp`), the per-tick solve (`armatureiksolve*.cpp`), the post-steps (`armatureikhang*.cpp`, `armatureikhead.cpp`), the soft body (`armaturesoftbody.cpp` and its parts) | the file comment of `armature.h`; the solve's stages in the file comment of `armatureiksolve.cpp` | Functions are grouped by defining file, **data by lifetime** (each banner says when its members are valid and who resets them). A new solve stage is a member function called from `solveIk` in order; a value two stages share goes into `IkSolveScratch` (`armatureiksolvestate.h`); a number goes into `armatureiksolvetuning.h` with its reason. |
| `IkRig` | `ikrig.cpp` (build), `ikrigstructure.cpp`, `ikrigvolumes.cpp`, `ikrigskin.cpp`, `ikrigdrag.cpp`, `ikrigpolicy.cpp`, `ikrigstepping.cpp`, `ikrigcontacts.cpp`, over `ikrig_constants.h` | the file comment of `scene/ik/ikrig.h` | A new function goes under its file's banner; a new data member at the **end** of the data. |
| `hair::Sim` | `scene/hair/hairsim.cpp` (its life: setup, the style hold, a tick, rest and sleep), `hairsubstep.cpp` (one substep: the stages of `Sim::Substep`), `hairframes.cpp` (the chain's frames, the cards' reach, the joints), over `hairsim_detail.h` | the file comment of `scene/hair/hair.h`; a tick's parts in `hairsim.cpp`'s, a substep's stages in `hairsubstep.cpp`'s | A new stage of the substep is a member of `Sim::Substep`, called in its order from `Sim::substep`; a constant goes into `hairsim_detail.h` with its reason, an A/B lever into the one file that reads it. A move meant to change nothing leaves `PoseStudioHairCheck --digest` as it was. |
| `Scene` | `scene.cpp` (the only one that records draw commands), `scenepicking.cpp`, `sceneposing.cpp`, `scenematerials.cpp` | `scene.h` | Posing calls here are forwarders to the active figure. |
| `Model` | `model.cpp`, `modelmaterials.cpp`, `modelbake.cpp`, `foldcontactfields.cpp`; its constructor's helpers are free functions in `zoneclass`, `softbodyfields`, `foldcontactfields` | `model.h` | New posing behaviour belongs in `Armature`, never in `Model` (see section 5). |
| `VulkanRenderer` | `vulkanrenderer.cpp` (the frame and the frame graph), `vulkanrenderer_vr.cpp`, `vulkanrenderer_offscreen.cpp`, over `vulkanrenderer_detail.h` | `vulkanrenderer.h` | A new pass is a step of `recordScenePasses`, so that VR Mode and the offscreen renders get it too. |
| `AssetManagerWidget` | `assetmanagerwidget.cpp`, `assetmanagerwidget_tree.cpp`, `assetmanagerwidget_menus.cpp`, `assetmanagerwidget_files.cpp` | `assetmanagerwidget.h` | The class is built twice (both library tabs): anything added is added to both. What differs between them is read from its `AssetManagerScope`, in the few places `assetmanagerwidget.cpp`'s file comment lists. |
| `MaterialPanel` | `materialpanel.cpp` (the mirror and the edits), `materialpanel_build.cpp`, `materialpanel_slots.cpp`, `materialpanel_files.cpp` | `materialpanel.h` | the list is `MaterialList` (`materiallist.{h,cpp}`) |
| The script runner (part of `VulkanWindow`) | `vulkanwindow_script.cpp` (the step driver), `vulkanwindow_script_commands.cpp`, `vulkanwindow_script_metrics.cpp`, over `vulkanwindow_script_detail.h` and `ikscript.h` | the three files' comments | A command is one branch of its family; a metric one branch of its family; both get a row in `tools/ikscripts/README.md`. |
| The IK harness (a tool, `namespace ikharness`) | `ikharness.cpp` (main), `report`, `simulator` with `scenariorun` (class `ScenarioRun`), `unitphases`, `realphases.cpp` with `realphases_basic.cpp`, `realphases_arm.cpp`, `realphases_floor.cpp`, `realphases_legs.cpp`, `realphases_skin.cpp`, `realphases_tied.cpp`, `realphases_touch.cpp`, `realphases_matrix.cpp`, `realphases_trunk.cpp` (class `RealPhases`) | `tools/ikharness/README.md`, "The files" | "Adding a phase" in that README. |

Smaller modules follow the same pattern without a class: the cartoon map (`toonmap.cpp` with
`toonmapfilter.cpp`, `toonmaptone.cpp`, `toonmapeye.cpp` over `toonmap_detail.h`), the fold
contact solver (`foldcontact*.cpp` over `foldcontact_detail.h`), the asset store (`assetstore.cpp`,
`assetfileops.cpp`, `assetpackage.cpp` over `assetstore_detail.h`), the splat cloud
(`splatcloud*.cpp` over `splatcloud_detail.h`), the rig standard's roles (`rigroles.cpp`,
`rigrolesinfer.cpp`, `rigrolenames.cpp`).

## 4. Three journeys through the code

The three paths a contributor most often has to follow. Each names the function to start reading
at; the functions' own comments carry the detail.

### Importing a file

A file reaches the scene the same way whether it was chosen in File → Import, double-clicked in a
library tab or named on the command line.

1. **Which route.** `ImportFormats::routeOf(path)` (`src/core/importformats.h`) answers from the
   extension: a static model, a Gaussian splat scene, a figure (native or rigged), or a material
   to apply. The callers — `MenuManager::importWithDialog`, `AssetManagerWidget::openWithinApp` —
   then call `ViewportWidget::importObj`, `importFigure` or `importSplat`.
2. **Queue or run.** `VulkanWindow::importOrQueue` makes the path absolute and, if the renderer
   does not exist yet, remembers the import; `VulkanWindow::runImport` picks the service (a hair
   preset imported with a figure in the scene is fitted onto her instead, as a model of its own
   attached to her: `fitHairFile`, in `vulkanwindow_hair.cpp`).
3. **The reader fills the format-neutral result.** Each service's `importInto` runs a Qt-free
   reader that produces a `ModelData` (`import/modeldata.h`): meshes of `Vertex`es grouped by
   material, each material's values, each texture as a *source* (a file path or embedded bytes —
   never decoded here), and optionally bones and skin weights.
   - A static mesh: `ImporterRegistry::forPath` → a `MeshImporter` (`import/obj/`).
   - A native figure: `FigureImporter::load` builds a `FigureData` (geometry, morphs baked in,
     skeleton, skin, pose correctives, materials), which `toModelData` (`import/figure/figuremodel`)
     converts.
   - A rigged FBX / glTF / USD file: its reader, then `finishRiggedModel` (facing, centre, floor),
     then `conformRigToStandard` (`scene/ik/rigconformer`), which gives a skeleton that carries no
     anatomy the rig standard's frames, limits and names — `docs/RIG_STANDARD.md`.
   - A splat scene: a `SplatData`, handed straight to `VulkanRenderer::addSplatModel`.
4. **The shared second half**, `ModelImportService::uploadModelData`, is the same for every mesh
   route: `decodeModelTextures` (`texturedecode`: every unique source decoded once, with Qt's
   codecs, size-capped, gutter-filled) → `applyImportSmoothing` → `bakeVertexAO` →
   `computeTangents` → `VulkanRenderer::addModel` → `Scene::addModel`, where the `Model`'s
   constructor builds the `Armature` and its rig, the soft-body fields and the pose correctives,
   and uploads every buffer and texture of the model in one batch (`ImmediateBatch`).

A new format therefore touches a reader and the route table, and nothing in the renderer.

### Posing: from a click to a skinned frame

1. **The click picks what the cursor is on.** `VulkanWindow::mousePressEvent` only routes; a left
   press goes to `beginJointGesture`, which asks `Scene::selectBoneAt`. That casts the cursor's
   ray against every figure's skin *as posed*, on the CPU (`Model::pickSurface`, `GroundSampler`),
   and selects the joint that weighs most on the skin at the hit; `pickBone` (`scene/bonepicker`)
   is the fallback for a click beside the silhouette.
2. **The drag begins.** `VulkanWindow::beginIkDrag` takes the undo snapshot, then
   `Scene::beginBoneIkDrag` → `Armature::beginIkDrag`, which has `IkRig::beginDrag` decide the
   drag's constraints once: which feet are planted and where their pins are, which joint the grab
   really drives, the support polygon.
3. **One solve a tick.** While the button is held, mouse moves only record a target. A 60 Hz timer
   (`VulkanWindow::onIkTick`) passes it through `IkCursorFilter` to `Armature::dragIkTo`. One tick
   (`dragIkTick`, mapped in the file comment of `armatureiksolve.cpp`) is: the rig's intents →
   `solveIk`, a sequence of stage functions that build one `JointSolver::Problem` (the unknowns,
   a posture term that makes the answer unique, rows for the cursor, the pins, balance, the floor
   and the body's own volumes) → the solved pose applied in full → the post-steps (idle arms hang,
   the head stays up) → the soft body's tick → live contacts and steps.
4. **Skinning.** Every pose change ends in `Armature::computeSkinMatrices`, which turns the
   posed skeleton into one dual quaternion a joint. The `Model` uploads them when the next frame
   is recorded, and the vertex shaders (`mesh.vert`, `shadow.vert`, both through
   `shaders/include/skinning.glsl`) blend them on the GPU, after adding the pose correctives'
   and soft-body fields' deltas (`shaders/include/correctives.glsl`).
5. **The release** (`releaseIkDrag`) hands over to a short animated settle (`settleIkTick`); when it
   ends, `finishIkSettle` commits one undo entry.

The division of labour to remember: **the rig decides what the drag's constraints are, one solver
finds the pose, and the pose is applied in full.** The IK harness runs steps 2–5 without a window,
which is why none of that code may touch Qt or Vulkan.

### A frame

Rendering is **event-driven**: nothing is drawn until something calls `requestUpdate()` on the
`VulkanWindow`. `VulkanWindow::renderFrame` then calls `VulkanRenderer::drawFrame`, whose
`recordCommandBuffer` records the passes in a fixed order (its comment is the reference):

1. The key light's **shadow map** — `Scene::recordShadowPass`.
2. The selection **outline mask**, when something is selected — `Scene::recordOutlinePass`.
3. The offscreen **HDR scene pass** (multisampled, linear light): the panorama backdrop, then
   `Scene::record` (opaque meshes, then see-through ones sorted far to near, wireframe variants by
   shade mode), the floor grid, the line overlays (`Scene::recordLineOverlay`: skeleton, pins,
   light markers).
4. The **photo pass** — Gaussian splats, into a layer of their own (`recordPhotoLayer`).
5. What the shade mode adds over the resolved scene: in the photoreal mode the subsurface blur and
   bloom (`PostProcess`); in the Cartoon Shaded mode the cartoon lines (`ToonLines`).
6. The swapchain pass: one fullscreen **composite** (tonemap, bloom, the photo layer, the outline).

Steps 2–5 are `recordScenePasses`, shared by the desktop frame, each eye of a VR frame and an
offscreen Cartoon render, so a pass added there appears in all three. The mesh shader
(`shaders/mesh.frag`) is one shader for every shade mode: the mode is a number in the per-frame
uniform block, and the shading picker's rows are the table `kShadeModes` (`scene/shademode.h`).

## 5. The rules of the code base

Each of these is load-bearing: something breaks, usually quietly, when it is not kept. The reason
is given with each one, because a rule whose reason is known gets kept.

### Layers

- **The engine core includes no Qt.** Everything under `rendering/`, `scene/`, `scene/ik/`,
  `scene/hair/`, `import/`, `util/` and `vr/` is C++17 with the standard library, GLM and (where it draws)
  Vulkan: `std::string` paths, `std::vector` bytes. What needs Qt (a file dialog, an image codec,
  a progress window, a preference) is done in the Qt-facing layer, the files at the root of
  `src/viewport/`, and handed down as plain data. *Why:* the check tools and the IK harness
  compile these sources as they are, with no window and no device; one Qt include and they stop
  linking.
- **`scene/armature*`, `scene/ik/` and `scene/hair/` include no Vulkan either.** They are the
  library `posestudio_ik`, the object code the harness and the hair's check run. New posing
  behaviour goes into `Armature`, never into `Model`: `Model`'s posing calls are forwarders, and
  what is written in `Model` the harness cannot reach.
- **Inside `rendering/` only the frame orchestrator knows the scene.** `VulkanRenderer` (the
  `vulkanrenderer*` files) includes `scene/` headers; every other rendering class takes what it
  needs as a plain struct (`rendering/ibldata.h`, `rendering/selectionstyle.h`).
- **The rest of the application sees the viewport as `ViewportWidget`**, plus the plain-data
  headers of the core that describe what is edited (`materialparams.h`, `lightingsettings.h`,
  `scenelight.h`, `scenecamera.h`, `toonsettings.h`, `jointtransform.h`, `shademode.h`). No file outside
  `src/viewport/` includes `vulkanwindow.h`. Something new the interface wants of the viewport is
  a function on `ViewportWidget` that forwards to the window.
- **The render engine is reached only through `render/renderengineapi.h`:** plain structs and one
  abstract class, no standard-library types across the boundary, every pointer borrowed until the
  render ends. Changing a struct there changes the binary contract: raise
  `POSESTUDIO_RENDER_API_VERSION` and rebuild the engine, the application and
  `PoseStudioRenderCheck` together.

### Drawing and editing

- **The viewport draws only when asked.** A frame is drawn after `requestUpdate()`; nothing
  redraws continuously. Code that changes what is seen (a pose, a material, a light, the camera, a
  finished background job) calls `requestUpdate()` afterwards, or the change shows only when
  something else asks for a frame.
- **The scene changes on the GUI thread, between frames.** A worker computes and hands its result
  back; it never touches the `Scene`, a widget or `PreferencesManager`. Because of this, posing,
  imports and edits need no locks.
- **A loop over all cores is `parallelFor`**, never threads started for the occasion. One pool
  serves every caller; who may call it and what must be joined before exit is under "The worker
  pool" in section 1.
- **An edit passes the gate first.** A drag, a settle after a release, a ground fall or an open
  dial edit may be in flight when another edit arrives. `VulkanWindow` has one gate in three
  widths, documented at `landAnimatedEdits()` in `vulkanwindow.h`: `landAnimatedEdits()` for code
  that only reads the scene (a save, a render), `closeSettlingEdits()` for an interaction that
  begins an edit of its own, `closeOpenPoseEdits()` for a discrete edit (undo, a pose utility, a
  pin, a pose load, a delete, an import). A new edit path that skips it produces undo entries that restore the
  wrong pose.
- **Device handles are owned.** Every raw Vulkan handle sits in a `UniqueDeviceHandle`
  (`rendering/vulkanhandles.h`) or a class that owns it, so a constructor that throws half way
  leaks nothing. Every `VkResult` goes through `VK_CHECK` (`rendering/vulkancommon.h`), which
  throws `VulkanError`; the window catches it and calls `failDevice()`, which releases the
  Vulkan objects and marks the device failed, so a lost device costs the viewport and not the
  application.
- **A block shared with a shader is pinned.** Each C++ struct that a shader also declares
  (`CameraUbo`, `LightUbo`, `MaterialGpu`, `Vertex`, the push-constant blocks) has a
  `static_assert` on its size beside it, and its GLSL twin is a file under `shaders/include/`.
  Change the two together. The assert catches a C++ side that drifted; nothing catches a GLSL side
  that did, except the picture.
- **Two shaders that must agree share one include.** The skinning and the corrective blend are in
  `skinning.glsl` and `correctives.glsl` because the shadow and outline passes must trace exactly
  the surface the mesh pass draws.

### One definition

When a helper exists, use it; when two files need the same thing, give it one home. The homes
that exist:

| What | Where |
|---|---|
| sRGB and ACES curves, luminance | `util/colorcurves.h` |
| Reading an environment lever | `util/envlever.h` |
| Smoothstep; a loop over all cores; ASCII lower-casing | `util/smoothstep.h`, `util/parallelfor.h`, `util/asciilower.h` |
| A gzip header; a spline through knots | `util/gzipheader.h`, `util/knotspline.h` |
| The bloom's blur passes for a radius (the GPU's passes and the processor's twin read one rule) | `util/bloompasses.h` |
| Composing a joint's Euler pose, and its inverse | `eulerMatrix` / `eulerFromMatrix` in `scene/ik/ikmath.h` |
| Reading a bone's name (side, digit, twist words) | `scene/ik/namerules.h` |
| Whether one body part's skin is inside another's, and which way is out | `scene/ik/skinshell.h` (the fields and probes), `IkRig::skinContacts` / `skinDepth` (`ik/ikrigskin.cpp`) |
| How far a hand or a forearm stands from the torso's skin | `Armature::skinGapToTrunk` → `IkRig::skinGapToTrunk` (`ik/ikrigskin.cpp`); the scripts' `skingap.<bone>`. For any point: `Armature::trunkSkinAt` (what the harness aims its touch gestures by) |
| What a limb pressing on a breast does | `scene/armaturebreastcontact.cpp`: the give the posing allows (`updateBreastGive` → `IkRig::setSkinGive`, a firm core under the skin's field) and the breast's own answer (`breastContactProject`, from `tickBreasts` and `refreshBreastContacts`) |
| How a pressed breast changes shape | `scene/armaturebreastsquash.cpp`: the strain a push puts the breast in (`breastSquashOf`, `updateBreastSquash`), where its body stands (`setupBreastSquash`), how much of a push the skin at a place takes (`breastBodyShare`, `breastAcross`, `breastFirmness`), and the twelve squash fields and three carry fields a breast's skin shows it by (`breastSquashFieldAt` → `softBodyFieldsOf` in `scene/softbodyfields.cpp`); the tab's **Squish** dial is `softbody::breastSquish()` |
| How a limb dents a breast where it lies | `scene/breastdent.{h,cpp}` (Qt-free, `BreastDent`: the breast's drawn skin read against the limbs' own skin, walked off them, the rim and the flow over a support), `scene/armaturebreastdent.cpp` (the limbs' skins, `breastDentShare` / `breastDentMost`); the GPU draws it as `CorrectiveKind::Dent` entries (`scene/correctiveset.h`), updated by `Model::updateBreastDent` |
| How the soft body goes on moving after a drag ends | the window's soft tail in `viewport/vulkanwindow_ik.cpp` (`continueSoftBody`, `onSoftTailTick`; a dial's change primes it, `primeDialSoftBody`), switched on per figure by `Armature::setSoftBodyTailOutside` (the harness never sets it) |
| How a figure's hair hangs, swings and lies on the body | `scene/hair/hair.h`, the map (what is built at import, what moves); the Model's side `scene/modelhair.cpp`, the Armature's `scene/armaturehair.cpp` (life), `armaturehaircollide.cpp` (collision) and `armaturehairtrace.cpp` (traces, measures); the cards' rounding at import `scene/hair/hairround.cpp`; the Soft Body Physics tab's **Hair** switch is `softbody::hairMotion()` and its dials `hairHold()`, `hairWeight()`, `hairSway()`; a VRM's spring-bone chains are read by `vrmSpringChains` (`import/gltf/vrmhumanoid.cpp`) into `ModelData::springChains`; a hair preset fitted onto a figure: `vulkanwindow_hair.cpp`, `FigureImporter::loadWearable` and `FigureImportService::attachInto`; the scripts' `fithair`, `removehair`, `hairjoints`, `hairguides`, `hairfree`, `hairswing`, `hairswingmax`, `hairdepth`, `hairfloor`, `hairmeshlow`, `hairmoving`, `wearables`, `selectionattached` |
| What each bone is to the rig (its role) | `scene/ik/rigroles.h`; the standard is `docs/RIG_STANDARD.md` |
| Which file extension takes which import route | `core/importformats.h` |
| Comparing and cleaning paths; names hidden from the browsers | `core/pathrules.h`, `core/hiddennames.h` |
| An open or save dialog that remembers its folder | `core/filedialogs.h` |
| The database connection; the `AssetLibraries` table | `appDatabase()` in `core/database.h`; `core/assetlibraries.h` (no SQL for that table anywhere else) |
| What kind of run this is (scripted, probing, isolated) | `core/runmode.h` |
| A preference key, a shared size, color or timing | `src/constants.h`; read and written through `PreferencesManager` |
| A properties tab's groups, rows and restore buttons | `properties/propertyrows.h`; a color row `properties/colorswatch.h`; an undo bracket `properties/editbracket.h` |
| A bounded number field; a dropdown | `DragNumberBox`, `MenuPickerButton` (`src/widgets/`) |
| A material's settings as a table; as JSON | `kFields` in `scene/materialparams.cpp`; `scene/materialjson.cpp` |
| A check tool's output, temporary folder and exit code | `tools/common/checktool.h` |

### Levers

A **lever** is an environment variable a developer sets to look at another behaviour without a
rebuild: `POSESTUDIO_…` in the application, `IK_…` in the solver and the harness. They are the
project's A/B convention. When a variant is tried and rejected, or a fix replaces an old
behaviour, the other side usually stays in the code behind a lever, so the comparison can be run
again. The rules:

- a lever is never a setting: nothing a user sees depends on one, and its default is the shipped
  behaviour;
- it is read once, into a constant, through `util/envlever.h`;
- it is named in the comment of the code it switches, with what it is the A/B of.

To find what a lever does, search the tree for its name. The ones that drive and trace a
scripted run or a harness run are described in `tools/ikscripts/README.md` and
`tools/ikharness/README.md`.

### Text, names and files

- **User-visible text goes through `tr()`**, one call per message (a long sentence is adjacent
  string literals inside one call, never two calls joined with `+`). No translation ships yet;
  the rule keeps one possible. The shading and view pickers' names are plain `const char*` in
  Qt-free tables, so each is listed once more in `kPickerNoops` (`viewportstrip.cpp`), with a
  `static_assert` on the count.
- **Every code file starts with the three-line licence notice**: the `SPDX-License-Identifier`
  line, the copyright line and the line that points at `LICENSE-ADDITIONAL-TERMS.txt`, as `//`
  comments in C++ and GLSL and `#` comments in CMake, Python and shell. Copy it from any file.
- **No vendor names.** The importers read other programs' formats, and the code, comments,
  documents, test scripts and commit messages name those formats by their file extensions and
  never by product, company or figure-line names. Vendor content (figures, skeleton dumps,
  reference pictures of them) is never committed: the tests that need it take a path from the
  environment and are skipped without it.
- **The project's own code compiles without warnings** at `/W4` (MSVC) or `-Wall -Wextra`. A
  target gets the settings from `posestudio_own_code()` (`cmake/CompilerSettings.cmake`), which
  also makes third-party include folders system folders so that only our own warnings show.
- **No platform branches.** Differences between Windows, macOS and Linux are absorbed by Qt and
  CMake. Writable data goes to `QStandardPaths::AppDataLocation`, never beside the executable.
- **The schema file is split on semicolons.** `resources/database/initialize.sql` is run at every
  start by a simple splitter (`splitSchemaStatements`): no statement and no comment in it may
  contain a semicolon. A new column also goes into `ensureSchemaCurrent()` (`core/database.cpp`),
  since existing databases never re-create a table.
- **Styling lives in one place.** The dark theme is `AppTheme::install` (`shell/apptheme.cpp`)
  and the modules under `resources/styles/`; a widget gets its look there, by its object name
  or a dynamic property. A style sheet set from C++ is the exception, for a color that is data (a
  swatch) or a floating window of its own.
- **A scripted run leaves the user's data alone.** Under `POSESTUDIO_IK_SCRIPT` the application
  works on a private copy of the database and stores no preference (`RunMode::isolated()`). A new
  feature that writes somewhere (a file, a preference, a library folder) checks it.
- **A user-visible change includes its manual page.** The manual is Markdown under
  `docs/manual/`, built into the application; `tools/manual/check_manual.py` (the `manual-check`
  test) fails on a broken link and warns for a menu label no page mentions. The change also gets
  an entry in `CHANGELOG.md`.

## 6. Where do I put…

Each row names the places a change of that kind touches. Where a list in C++ and a list somewhere
else must agree, a `static_assert` or a configure check usually says so when one is forgotten; the
rows mention it where it does.

| To add… | Touch |
|---|---|
| **A source file** | The application's list, `add_executable(PoseStudio …)` in `CMakeLists.txt`, under its subsystem. A new folder under `src/` also goes into `target_include_directories` there (headers are included by bare name). A file of `scene/armature*`, `scene/ik/` or `scene/hair/` goes into `posestudio_ik`'s list instead, and one of `import/figure/` into `posestudio_figureimport`'s: each source is listed once (a new folder of `posestudio_ik`'s goes into its `target_include_directories` too: the harness and the hair's check include through it). Start the file with the licence notice. |
| **A primitive shape** (Create → Primitive) | A `PrimitiveKind` with its name and key in `scene/primitives.h`, its builder in `primitives.cpp` (metres, on the floor at the origin, normals out), its row in `MenuManager::buildCreateMenu`, its checks in `tools/primitives/check_primitives.cpp`, a line of `docs/manual/creating.md`. Nothing else: the project file, the script command and the Scene panel go by the key and the name. |
| **A static model format** | A reader under `import/<format>/` that implements `MeshImporter` (`import/meshimporter.h`) and returns `ModelData`; one `push_back` in `ImporterRegistry`'s constructor (`import/importerregistry.cpp`); its extension in `core/importformats.h`; a row in the `importFormats` table of `shell/menumanager.cpp`; the sources and the include folder in `CMakeLists.txt`. A case in `tools/importcheck/`. |
| **A rigged character format** | A reader under `import/<format>/` that fills `ModelData` with meshes, skin weights and raw bones and ends with `finishRiggedModel` (`import/rigged/riggedimport.h`); a branch in `RiggedImportService` (`riggedimportservice.cpp`), which then runs `conformRigToStandard`; the extension in `core/importformats.h` and the menu table. The reader gives the bones as the file has them: frames, limits, rotation orders and names are the conformer's (`docs/RIG_STANDARD.md`). A new library also gets its licence file in `packaging/licenses/`, a line in `NOTICES.txt` there and a row in `ATTRIBUTIONS.md`. |
| **A third-party library** | Its `FetchContent` declaration in `cmake/Dependencies.cmake`, pinned to a tag or commit; the licence file and notices as above. It must be compatible with the AGPL and not GPL-only (`LICENSING.md`). |
| **A shade mode** | A row in `kShadeModes` (`scene/shademode.h`) and its name in `kPickerNoops` (`viewportstrip.cpp`; the count is asserted). A new look is a new `fragMode` branch in `shaders/mesh.frag`; a mode that only combines an existing look with a wireframe or a fill needs no shader change. The mode's name is what a project file stores (`projectShadeModeName` in `scene/projectfile.h`), so renaming a row needs an alias there. The manual's Shading and Display page. |
| **A shader, or a shared GLSL file** | The file in `src/viewport/shaders/` (shared code in `shaders/include/`); its name in `SHADER_SOURCES` (or `SHADER_INCLUDES`) in `cmake/Shaders.cmake` and in `kShaderNames` (`rendering/shaderlibrary.h`). Configuration stops if the two lists disagree. A second build of one source with a define is a `SHADER_VARIANTS` entry. |
| **A value in the per-frame block, or a push constant** | The C++ struct (`scene/cameraubo.h`, `scene/mesh.h`, …), its `static_assert`, and the GLSL twin in `shaders/include/`, together. |
| **A properties tab** | A panel class in `src/properties/`, built from `propertyrows` (`makeScrollColumn`, `addGroup`, `makeScrubRow`, `rowWithRestore`) so that it looks and behaves like the others; one `sidePanel->addTab(…)` in `main.cpp` (or, for
settings of a selected thing, a page of `PropertiesPanel`); what it edits reached through new forwarding functions on `ViewportWidget`. Give its controls a `testId` property so a script can drive them. A manual page. |
| **A setting that belongs to the scene** (a lighting dial, a cartoon setting) | The field in its plain struct and its row in the struct's table: `kLightingFloats` / `kLightingSwitches` (`scene/lightingsettings.h`), `kToonFields` / `kToonColors` (`scene/toonsettings.cpp`). The tables drive the project file, the script commands and, for the cartoon settings, the tab's rows; a missing row fails a `static_assert`. Then the shader or solver that reads it. |
| **A preference** | A key `PREF_…` in `src/constants.h`; read and written through `PreferencesManager` (GUI thread only); a control on a page in `src/preferences/`. A new page is a `PreferencesPanel` subclass and one `addPanel()` call in `PreferencesDialog`'s constructor. No schema change: preferences are name and value rows. |
| **A material setting** | The member of `MaterialParams` and its `MaterialField` (or `MaterialColor`, `MaterialMap` for a texture slot, `MaterialLayer` for a section switch) in `scene/materialparams.h`, with its row in `kFields` (`materialparams.cpp`); its key in `scene/materialjson.cpp`, which serves saved materials and projects alike; a row in the Materials tab (`properties/materialpanel_build.cpp`). To draw it: `MaterialGpu` in `scene/mesh.h`, its twin `shaders/include/material.glsl`, `Mesh::packGpu`. To render it: `renderMaterial` (`scene/renderexport.cpp`) and, for a new quantity, the engine's interface. Then the importers that can supply it. |
| **A menu entry** | The `build…Menu` function of its menu in `shell/menumanager.cpp`. An action that depends on the scene's state is enabled and disabled where the others are, not left always on. The manual check warns until a page mentions its label. |
| **A script command or metric** (for the in-app tests) | A command is one `command.is("name", …)` branch in the family it belongs to in `vulkanwindow_script_commands.cpp` (`scriptPoseCommand`, `scriptMaterialCommand`, `scriptUiCommand`, …); a metric one branch of its family in `vulkanwindow_script_metrics.cpp`. A command of one feature may live in that feature's file. Add its row to `tools/ikscripts/README.md`. A widget is reached by its `testId`; nothing synthesizes desktop input. |
| **An in-app test script** | A `.txt` under `tools/ikscripts/` (the root folder is the suite `run_all.sh` runs on the base figure; the subfolders need their own assets or the render engine and are run by `run_extra.sh`). See `tools/ikscripts/README.md`. |
| **A check** | In the tool that covers the module: `tools/<name>/`, a `check(…)` call from `tools/common/checktool.h`. See "Writing a check" in `tools/README.md`: a check is first seen to fail on the fault it is for. |
| **A check tool** | A folder under `tools/`, a `posestudio_check_tool(…)` call in `cmake/Tools.cmake` (which registers the CTest test), a row in `tools/README.md` ("Adding a tool"). |
| **An IK harness phase** | A block in the family it belongs with, `tools/ikharness/realphases_<group>.cpp`; "Adding a phase" in `tools/ikharness/README.md`. |
| **Posing behaviour** | In `Armature` (`scene/armature*.cpp`) or the rig (`scene/ik/`). A step of the per-tick solve is a member function declared in `armature.h`'s stage list and called from `solveIk` (`armatureiksolve.cpp`); what two stages share goes into `IkSolveScratch` (`armatureiksolvestate.h`); every tuning number, with its reasoning, into `armatureiksolvetuning.h` (the rig's into `ik/ikrig_constants.h`). Then a harness phase that fails without it. |
| **An undoable kind of edit** | A member of `UndoEntry::Kind` (`vulkanwindow.h`) and its case in `swapUndoEntry` (`vulkanwindow_undo.cpp`); the edit brackets itself (a begin, the changes, an end) so that a scrub is one entry, and passes the gate of section 5. |
| **A library tab** (a second browser like Materials Library) | A factory in `assets/assetmanagerscope.cpp` beside `AssetManagerScope::materialsLibrary()`; the folder in `core/librarypaths`; one `addTab` and one `MenuManager::addLibraryBrowser` call in `main.cpp`. The widget itself is not subclassed. |
| **A database table or column** | A `CREATE … IF NOT EXISTS` statement in `resources/database/initialize.sql` (no semicolons inside it); for a column of an existing table also a step in `ensureSchemaCurrent()` (`core/database.cpp`). A case in `tools/assetdb/`. |
| **An icon, a style module, a resource** | The file under `resources/` and its line in `resources/resources.qrc`; a style module is also added to the load order in `shell/apptheme.cpp`. |
| **A manual page** | A Markdown file in `docs/manual/` and its entry in `docs/manual/manual.json`; the writing rules are in `docs/manual/README.md`. |

## 7. Building, running and testing

This section says what exists and where it is described. The commands themselves are in the
documents it links to, each kept beside the thing it describes.

### Building

A fresh clone needs Qt 6, CMake and the Vulkan SDK; every other library is fetched by CMake at
configure time. The prerequisites and the two commands are in
[README.md, "Building from Source"](../README.md). Three things worth knowing beyond it:

- **The build is one CMake project in a handful of files.** `CMakeLists.txt` holds the libraries and the
  application; `cmake/CompilerSettings.cmake` the warning level and platform settings;
  `cmake/Dependencies.cmake` every fetched library; `cmake/Shaders.cmake` the shader list and the
  `glslc` rules; `cmake/Tools.cmake` the check tools and their tests.
- **The render engine is opt-in** (`-DPOSESTUDIO_WITH_CYCLES=ON`, `cmake/CyclesEngine.cmake`). It
  needs git-lfs, fetches a good deal more and builds a plugin beside the executable; nothing
  else depends on it. [docs/RELEASING.md](RELEASING.md) has its build in detail.
- **The AI Enhance helper is opt-in too** (`-DPOSESTUDIO_WITH_AI_ENHANCE=ON`,
  `cmake/EnhanceEngine.cmake`). It fetches stable-diffusion.cpp and ggml at a pinned commit and
  builds the helper beside the executable (the first build compiles ggml's Vulkan shaders, a
  matter of minutes).
- **Shaders are compiled by the build** and copied beside the executable, where the renderer
  loads them by name at run time. An edit to a shared `.glsl` file recompiles the shaders.

### Running, and reading its output

Start the built executable; a model, figure, project or pose file on the command line is opened.
On Windows the application is a windowed program: started from a terminal it writes its log to
that terminal, and started by double-click it opens no console
(`shell/consoleattach.h` describes the cases, including the one shell whose plain `>`
redirection collects nothing). Log lines carry a tag in brackets, such as `[figure]`,
`[environment]`, `[update]`, `[vr]` or `[ikscript]`. An ordinary run also writes every line to
the session's log file (Help → Open Log Folder; `src/diagnostics/applog.h`), with `[perf]` lines
for how long things took; a scripted run does not, unless `POSESTUDIO_DIAG_DIR` names a folder.

Most subsystems have a **trace lever**, an environment variable that makes them print what they
are doing (`POSESTUDIO_PICK_TRACE`, `POSESTUDIO_IK_TRACE`, `POSESTUDIO_RENDER_TRACE`, …). Search
the code for `_TRACE` to see what there is; each is described where it is read.

### Testing: three layers

| Layer | What it runs | What it is for | Guide |
|---|---|---|---|
| **The check tools** (CTest) | Small programs, one a module, that link the module's own sources and print one line a check | Everything that can be judged without a window: file formats, importers on synthetic files, the compositors, the database, the asset store, the render bridge | [tools/README.md](../tools/README.md) |
| **The IK harness** | `PoseStudioIkHarness`: the real drag loop of `Armature` on a skeleton dumped from a figure, one scripted gesture a phase, each with gated measurements | Any change to posing, the rig, contacts, balance, the solver | [tools/ikharness/README.md](../tools/ikharness/README.md) |
| **The in-app scripted runs** | The application itself, driven by a script through its own picking, dragging and widget code, with numbers asserted and frames saved as pictures | What only the whole program shows: picking, undo, the tabs, project files, what a pose or a material *looks* like | [tools/ikscripts/README.md](../tools/ikscripts/README.md) |

How they fit together:

- `ctest` runs the first layer and the harness. Two tests can read **Skipped**: the harness's
  figure phases without a skeleton dump, and the render engine's check in a build without the
  engine. Skipped is not passed; before a change to posing or to the render bridge is called
  done, run that test for real.
- **Figures are not in the repository.** They are other vendors' content. The harness takes a
  skeleton dump you make from a figure you have (`POSESTUDIO_DUMP_SKELETON`, described in its
  guide), and the scripted runs take a figure preset from `POSESTUDIO_TEST_FIGURE`. The scripts
  under `tools/ikscripts/` subfolders, and the check tools, make their own synthetic assets.
- **A scripted run does not touch your settings or your library**, and takes no input from the
  desktop: it can run while you work.
- **A change to what is seen is looked at.** The scripted runs save frames and lay them out as a
  contact sheet, and can compare them with reference pictures of an earlier run. Numbers have
  passed while the picture was wrong more than once in this project's history; a posing or
  shading change is not done until someone has looked at its sheet.
- **A new check is first seen to fail.** Write it, break the code it is for, watch it report the
  break, restore the code. A check that cannot fail says nothing.

### The other documents

| Document | What it is |
|---|---|
| [README.md](../README.md) | What the project is, what works today, how to build |
| [.github/CONTRIBUTING.md](../.github/CONTRIBUTING.md) | How to contribute: the contributor licence agreement, pull requests, style |
| [docs/INSTALL.md](INSTALL.md) | Installing a released build (for users) |
| [docs/manual/](manual/) | The User Manual, as shown in the application under Help; [its README](manual/README.md) says how to add or change a page |
| [docs/RIG_STANDARD.md](RIG_STANDARD.md) | The rig standard: the roles every skeleton is read into, and how an imported rig is conformed to them |
| [docs/RELEASING.md](RELEASING.md) | Cutting a release: the workflow, the installer, the render engine's build and licences |
| [tools/README.md](../tools/README.md) | Every test tool, how to run them, how to write a check |
| [CHANGELOG.md](../CHANGELOG.md) | What changed in each version; also the manual's What's New page |
| [LICENSING.md](../LICENSING.md) | The licence in plain terms (AGPL v3 with additional terms), and commercial licensing |
| `CLAUDE.md` | The design record: why each subsystem is the way it is, with what was measured. Long; search it |
