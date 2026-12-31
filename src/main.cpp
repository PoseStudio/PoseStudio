// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file main.cpp
 * @brief Application entry point: boots core services, then builds the main window.
 *
 * Construction and wiring: the theming lives in shell/apptheme.*, the database bootstrap in
 * core/database.*, the document's life (New / Open / Save, the close gate, the window title, the
 * scene kept across a restart) in shell/documentactions.*. What is decided here is the startup
 * ORDER — the theme first (before the first widget polishes, and before the one message that
 * can precede the window: a database that could not be opened); then the database and the
 * preferences cache, which must be ready before any UI that might read from them gets
 * constructed; then the window, the menus, the viewport and the panels — and what the files
 * named on the command line do.
 */

#include "applog.h"
#include "database.h"
#include "devlevers.h"
#include "documentactions.h"
#include "enhanceservice.h"
#include "errorreporter.h"
#include "importformats.h"
#include "menumanager.h"
#include "materialpanel.h"
#include "perflog.h"
#include "softbodypanel.h"
#include "propertiespanel.h"
#include "splashoverlay.h"
#include "whatsnewdialog.h"
#include "preferencesmanager.h"
#include "runmode.h"
#include "scenepanel.h"
#include "selectionsettings.h"
#include "systeminfo.h"
#include "installping.h"
#include "updatecheck.h"
#include "assetmanagerwidget.h"
#include "apptheme.h"
#include "consoleattach.h"
#include "constants.h"
#include "environmentpanel.h"
#include "viewport/viewportwidget.h"

#include <QApplication>
#include <clocale>
#include <QDebug>
#include <QDir>
#include <QJsonObject>
#include <QMainWindow>
#include <QMessageBox>
#include <QScreen>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QString>

int main(int argc, char *argv[]) {
    PerfLog::start();        // (the session's clock: every time the log and a report state is measured from here)
    ConsoleAttach::attach(); // (first: what is printed from here on reaches the terminal that started us — shell/consoleattach.h)
    QApplication app(argc, argv);

    // Numeric parsing and formatting must be locale-independent: Qt installs the desktop's
    // locale (LC_NUMERIC included), and a comma-decimal one makes atof() stop at the decimal
    // dot — cgltf then reads a glTF matrix entry like -4.37e-08 as -4, and a figure imports
    // stretched. The UI language stays Qt-side (QLocale + the translators); the C numeric
    // locale is the app's own business.
    std::setlocale(LC_NUMERIC, "C");
    // App identity. Must be set before any QStandardPaths lookup: the per-user data dir the
    // database now lives in (AppDataLocation) is derived from these names, so initializeDatabase
    // below depends on it. Keep this first.
    QApplication::setApplicationName(QStringLiteral("PoseStudio"));
    // (NO setApplicationDisplayName. With an explicit display name Qt appends " - <name>" to every
    // window title that does not already end with it — on Windows and X11 — and the main window's
    // title ends with the VERSION: its bar read "PoseStudio 0.4.4 - PoseStudio", a document's
    // "*scene.pss — PoseStudio 0.4.4 - PoseStudio", and every dialog carried the suffix too.
    // Without one the titles are what the code writes, and applicationDisplayName() still
    // answers with the application name.)

    // THE SESSION'S LOG (diagnostics/applog.h), as early as the folder it lies in can be named:
    // from here on every message — Qt's and the engine's own stderr lines — is in a file, a
    // crash leaves a record, and a critical message becomes an error report (errorreporter.h).
    // Neither in an isolated run.
    AppLog::start();
    ErrorReporter::attachToLog();

    // --- 1. Branding & theming (window icon, Fusion proxy style, the QSS modules, menu shadows) ---
    // First of all: it reads neither the database nor a preference, and the one message that can
    // come up before there is a window — the database could not be opened, below — wears it.
    AppTheme::install(app);
    DevLevers::traceWindows(); // (POSESTUDIO_WINDOW_TRACE=1: every top-level window shown, for a widget shown before it has a parent)

    // --- 2. Core services & data layer ---
    // Fail here, with a clear error, rather than confusingly the first time some unrelated widget
    // tries to run a query later.
    QString databaseError;
    bool    databaseReady = false;
    {
        PerfLog::Scope scope("startup.database");
        databaseReady = initializeDatabase(DbInitMode::Normal, &databaseError);
    }
    if (!databaseReady) {
        qCritical().noquote() << "[database] PoseStudio cannot launch without its settings database:" << databaseError;
        // SAID TO THE USER, not only logged: a GUI process's log goes nowhere a user sees, and a
        // profile that is read-only or full, or a database file another program holds, looked
        // like PoseStudio "does nothing" when started. (Not in a probing run: nobody is there
        // to close the box, and its runner reads the exit code.)
        if (!RunMode::probing()) {
            QMessageBox::critical(
                nullptr, QStringLiteral("PoseStudio"),
                QObject::tr("PoseStudio cannot start: its settings database could not be opened.\n\n"
                            "%1\n\n%2\n\n"
                            "Check that the folder exists and can be written to, and that no other program "
                            "holds the file open.")
                    .arg(QDir::toNativeSeparators(databaseFilePath()), databaseError));
        }
        // No window will come and no preference can be read: the report of this is put in the
        // queue as it is, for the next session that starts (which asks, or sends, as its
        // settings say).
        ErrorReporter::saveEarly();
        AppLog::finish();
        return -1;
    }

    PreferencesManager::instance().loadFromDatabase();
    // (An isolated scripted run has read none of the stored settings — PreferencesManager::
    // isolatedRun — so everything from here on starts at its default in one: its gates and
    // pictures are calibrated on the defaults, whatever the user has dialed in.)
    pose::SoftBodyPanel::applyStoredSettings(); // (the soft body's switches and dials, before any figure is imported)
    // The AI Enhance pass's model folders: the user's library and Preferences > Assets' list (read
    // when the pass is first used; enhanceservice.h).
    pose::EnhanceService::setFoldersProvider(&pose::EnhanceService::applicationFolders);

    // --- 3. Main window layout ---
    PerfLog::Scope windowScope("startup.window", 0.0);
    QMainWindow    mainWindow;
    // The document's keeper (see documentactions.h): it titles the window — the plain
    // application title until there is a document — and gates its close on unsaved changes.
    DocumentActions *documents = new DocumentActions(&mainWindow);

    // Size the window relative to the screen rather than using a fixed pixel size,
    // so it's usable on both small laptop displays and large monitors. The height-derived
    // width must still be clamped to the screen: on portrait or 5:4 displays height × 1.4
    // exceeds the available width and the window would open wider than the desktop.
    if (QScreen *screen = app.primaryScreen()) {
        const QRect screenGeometry = screen->availableGeometry();
        const int width = qMin(static_cast<int>(screenGeometry.height() * 1.4),
                               static_cast<int>(screenGeometry.width() * 0.95));
        mainWindow.resize(width, static_cast<int>(screenGeometry.height() * 0.80));
    }

    MenuManager *menuManager = new MenuManager(&mainWindow, documents);
    menuManager->setupMenus();

    QSplitter *mainSplitter = new QSplitter(Qt::Horizontal, &mainWindow);

    // The 3D viewport: a self-contained Vulkan-backed widget. Everything graphics-API
    // related lives behind this facade (see src/viewport/). If Vulkan is unavailable it
    // degrades to an inline message rather than failing to launch.
    pose::ViewportWidget *viewport = new pose::ViewportWidget(mainSplitter);
    // Preferences → Selection: the stored color and opacity of the selection outline and of the
    // joint highlight.
    viewport->setSelectionOutline(SelectionSettings::outlineColor(), SelectionSettings::outlineDrawnOpacity());
    viewport->setJointHighlight(SelectionSettings::jointColor(), SelectionSettings::jointDrawnOpacity());
    viewport->setJointHover(SelectionSettings::hoverColor(), SelectionSettings::hoverDrawnOpacity());

    documents->setViewportWidget(viewport); // (the window title follows the document from here on)
    // What an error report says of the scene: how MANY of each kind of thing it holds, and
    // nothing of what they are (no names, no files).
    SystemInfo::setSceneProvider([viewport]() {
        int figures = 0, objects = 0, splats = 0, hair = 0, lights = 0, cameras = 0, nulls = 0, bones = 0;
        for (const pose::OutlineItem& item : viewport->outlineView().items) {
            switch (item.kind) {
            case pose::OutlineKind::Figure: ++figures; bones += item.detail; break;
            case pose::OutlineKind::Object: ++objects; break;
            case pose::OutlineKind::Splat: ++splats; break;
            case pose::OutlineKind::Hair: ++hair; break;
            case pose::OutlineKind::Light: ++lights; break;
            case pose::OutlineKind::Camera: ++cameras; break;
            case pose::OutlineKind::Null: ++nulls; break;
            default: break;
            }
        }
        return QJsonObject{{QStringLiteral("figures"), figures}, {QStringLiteral("bones"), bones},
                           {QStringLiteral("objects"), objects}, {QStringLiteral("splats"), splats},
                           {QStringLiteral("hair"), hair},       {QStringLiteral("lights"), lights},
                           {QStringLiteral("cameras"), cameras}, {QStringLiteral("nulls"), nulls}};
    });

    // THE SIDE COLUMN: the Scene panel (everything in the scene, as a tree: src/outliner/) above
    // the tabs, a handle between the two — the panel is always there, whichever tab is in front.
    QSplitter *sideSplitter = new QSplitter(Qt::Vertical, mainSplitter);
    sideSplitter->setChildrenCollapsible(false);
    pose::ScenePanel *scenePanel = new pose::ScenePanel(viewport, sideSplitter);
    QObject::connect(viewport, &pose::ViewportWidget::sceneOutlineChanged, scenePanel, &pose::ScenePanel::refresh);

    QTabWidget *sidePanel = new QTabWidget(sideSplitter);
    sidePanel->setProperty("testId", QStringLiteral("sidepanel")); // (a script's `ui pick sidepanel 0 <tab>` brings a tab forward)
    sidePanel->setTabPosition(QTabWidget::West);

    // The Properties tab, FIRST: whatever is selected — a figure or an object (its Transform and
    // Dimensions), one of her joints (its rotation dials), a light, a camera (see PropertiesPanel;
    // it holds the joint, light and camera pages that were the Transform, Lights and Camera tabs
    // until 2026-12-30).
    sidePanel->addTab(new pose::PropertiesPanel(viewport), QObject::tr("Properties"));
    AssetManagerWidget *assetsTab = new AssetManagerWidget();
    sidePanel->addTab(assetsTab, QObject::tr("Asset Manager"));
    // The Materials tab: the selected object's material zones as sliders (see MaterialPanel).
    pose::MaterialPanel *materialsTab = new pose::MaterialPanel(viewport);
    sidePanel->addTab(materialsTab, QObject::tr("Materials"));
    // The Materials Library tab: the Asset Manager's own widget, built a second time over the one
    // folder "My PoseStudio Library/Materials" (see assetmanagerscope.h). Same class, same code:
    // what the manager learns, both tabs learn.
    AssetManagerWidget *materialsLibraryTab =
        new AssetManagerWidget(AssetManagerScope::materialsLibrary());
    sidePanel->addTab(materialsLibraryTab, QObject::tr("Materials Library"));
    // The Soft Body Physics tab: the switches and dials of the breasts, the buttocks, the thighs and
    // the fold contact at knees and elbows (see SoftBodyPanel).
    sidePanel->addTab(new pose::SoftBodyPanel(viewport), QObject::tr("Soft Body Physics"));
    // The Environment tab: live image-based-lighting controls for the viewport (see EnvironmentPanel).
    pose::EnvironmentPanel *environmentTab = new pose::EnvironmentPanel(viewport);
    sidePanel->addTab(environmentTab, QObject::tr("Environment"));
    // (The Cartoon tab — the cartoon renderer's settings — is the Render window's since
    // 2026-12-12: MenuManager::openRenderWindow hands it over.)
    // Developer lever: POSESTUDIO_TAB=<title> starts on that side tab (the scripted test's
    // `uishot` then pictures it — tools/ikscripts/README.md).
    if (const QString startTab = qEnvironmentVariable("POSESTUDIO_TAB"); !startTab.isEmpty()) {
        for (int i = 0; i < sidePanel->count(); ++i) {
            if (sidePanel->tabText(i).compare(startTab, Qt::CaseInsensitive) == 0) {
                sidePanel->setCurrentIndex(i);
            }
        }
    }

    menuManager->setAssetManagerWidget(assetsTab);
    menuManager->addLibraryBrowser(materialsLibraryTab);
    menuManager->setViewportWidget(viewport);

    // Double-clicking an asset in the grid imports it into the viewport — the same entry points the
    // menu and command-line "open with" use: an .obj as a static model, a character figure (.duf/.dsf)
    // through the figure pipeline.
    // Every library tab opens what it holds the same way.
    for (AssetManagerWidget *browser : {assetsTab, materialsLibraryTab}) {
        QObject::connect(browser, &AssetManagerWidget::importModelRequested,
                         viewport, &pose::ViewportWidget::importObj);
        QObject::connect(browser, &AssetManagerWidget::importFigureRequested,
                         viewport, &pose::ViewportWidget::importFigure);
        QObject::connect(browser, &AssetManagerWidget::importSplatRequested,
                         viewport, &pose::ViewportWidget::importSplat);
        // … and a saved material (.psm) is not opened but APPLIED: put on the zone the Materials
        // tab shows.
        QObject::connect(browser, &AssetManagerWidget::applyMaterialRequested,
                         materialsTab, &pose::MaterialPanel::applyMaterialFile);
        // … and a pose is applied onto the figure being posed, a project opened as File → Open
        // opens one (behind its unsaved-changes question), a panorama made the scene's
        // environment — where they went to the operating system's application for them.
        QObject::connect(browser, &AssetManagerWidget::applyPoseRequested, menuManager, &MenuManager::applyPoseFile);
        QObject::connect(browser, &AssetManagerWidget::openProjectRequested, documents, &DocumentActions::openProjectFile);
        QObject::connect(browser, &AssetManagerWidget::environmentRequested,
                         environmentTab, &pose::EnvironmentPanel::setEnvironmentFile);
        // … and a picture in a Backdrops folder made the image backdrop.
        QObject::connect(browser, &AssetManagerWidget::backdropRequested,
                         environmentTab, &pose::EnvironmentPanel::setBackdropImageFile);
    }
    // The Materials folder lies inside a library the Asset Manager browses too: files one browser
    // renamed, moved, deleted or installed are read again by the other — at once while that one
    // is on show, else when it next is (refreshWhenShown: a hidden tab's tree rebuilt inside
    // the other tab's operation was that operation's latency).
    QObject::connect(assetsTab, &AssetManagerWidget::assetFilesChanged, materialsLibraryTab, &AssetManagerWidget::refreshWhenShown);
    QObject::connect(materialsLibraryTab, &AssetManagerWidget::assetFilesChanged, assetsTab, &AssetManagerWidget::refreshWhenShown);
    // (The scripted in-app test's `asset` command: the Materials Library's file operations.)
    QObject::connect(viewport, &pose::ViewportWidget::libraryOperationRequested, materialsLibraryTab, &AssetManagerWidget::runFileOperation);
    // A material saved from the Materials tab appears in the Materials Library the next time
    // that tab is looked at (the save is made from the Materials tab: the library is hidden) —
    // and in the Asset Manager, which browses the library the Materials folder lies in.
    QObject::connect(materialsTab, &pose::MaterialPanel::materialSaved, materialsLibraryTab,
                     [assetsTab, materialsLibraryTab](const QString&) {
                         materialsLibraryTab->refreshWhenShown();
                         assetsTab->refreshWhenShown();
                     });

    sideSplitter->addWidget(scenePanel);
    sideSplitter->addWidget(sidePanel);
    sideSplitter->setStretchFactor(0, 0); // (a taller window gives its room to the tabs)
    sideSplitter->setStretchFactor(1, 1);
    // How the room is shared is the user's (the handle between the two), kept from one session
    // to the next; a first start gives the panel about a quarter of the column.
    {
        const QByteArray stored = QByteArray::fromBase64(
            PreferencesManager::instance().getValue(Constants::PREF_SCENE_PANEL_SPLIT, QString()).toString().toLatin1());
        if (stored.isEmpty() || !sideSplitter->restoreState(stored)) {
            sideSplitter->setSizes({240, 720});
        }
        // (Stored once the handle has rested: a write per mouse move would be a transaction each.)
        QTimer *splitStore = new QTimer(sideSplitter);
        splitStore->setSingleShot(true);
        splitStore->setInterval(400);
        QObject::connect(sideSplitter, &QSplitter::splitterMoved, splitStore, qOverload<>(&QTimer::start));
        QObject::connect(splitStore, &QTimer::timeout, sideSplitter, [sideSplitter]() {
            PreferencesManager::instance().setValue(Constants::PREF_SCENE_PANEL_SPLIT,
                                                    QString::fromLatin1(sideSplitter->saveState().toBase64()));
        });
    }

    mainSplitter->addWidget(viewport);
    mainSplitter->addWidget(sideSplitter);
    mainSplitter->setSizes({1500, 500});

    mainWindow.setCentralWidget(mainSplitter);

    // --- 4. Execution ---
    // A SCRIPTED RUN (POSESTUDIO_IK_SCRIPT) opens BEHIND every other window and takes no focus:
    // it is started on a desktop someone is working at, and a window that jumps in front of their
    // work gets minimized — and a minimized window draws no frame, so the run's shots never come
    // (its frames are read back from the GPU: an occluded window serves as well as a visible
    // one). POSESTUDIO_IK_SCRIPT_FRONT=1 opens it as any other run, to watch a script go.
    if (RunMode::scripted() && !qEnvironmentVariableIsSet("POSESTUDIO_IK_SCRIPT_FRONT")) {
        mainWindow.setAttribute(Qt::WA_ShowWithoutActivating);
        mainWindow.setWindowFlag(Qt::WindowStaysOnBottomHint);
    }
    mainWindow.show();
    windowScope.finish();

    // ERROR REPORTS (diagnostics/errorreporter.h): from here on what goes wrong is queued and —
    // with the user's yes, asked for once — sent; a few seconds in, the sessions before this one
    // are looked at for a crash they left. Owned by the main window, as the ping is.
    ErrorReporter::start(&mainWindow);
    // A log-off or a shutdown may end the process without a word: such an end is the user's own.
    QObject::connect(&app, &QGuiApplication::commitDataRequest, &app, []() { AppLog::sessionEndsFromOutside(); },
                     Qt::DirectConnection);

    // Boot branding screen; dismisses itself on the user's next click anywhere. A SCRIPTED RUN
    // (POSESTUDIO_IK_SCRIPT) has none: nobody is there to dismiss it, and the press that
    // dismisses it is CONSUMED — the first mouse press a script sent to a widget (`ui scrub`, an
    // `app click`) went to the splash and did nothing.
    if (!RunMode::scripted()) {
        SplashOverlay *splash = new SplashOverlay(&mainWindow);
        splash->show();
        // The What's New window (see whatsnewdialog.h): on the first start of a new version, its
        // release notes — raised once the splash is dismissed, so they are the first thing seen of
        // the version and never sit under the branding. (POSESTUDIO_WHATS_NEW=1 raises it at once:
        // DevLevers::arm, below.)
        QObject::connect(splash, &SplashOverlay::dismissed, &mainWindow, [&mainWindow]() {
            WhatsNewDialog::showIfUpdated(&mainWindow);
            ErrorReporter::allowPrompt(); // (its one question never comes up over the splash)
        });
    }

    // "Open with" / drag-onto-exe convenience: open the files passed on the command line, each
    // as a double-click on it in a library tab opens it — ONE router, AssetManagerWidget::
    // openWithinApp: a model, a figure (native, or a rigged FBX / glTF / USD) or a splat scene is
    // imported, a saved material / MaterialX document / shader preset is applied to the zone the
    // Materials tab shows, a material preset (an object's named surfaces) is put on the objects
    // imported before it, a panorama becomes the environment, a content-library script is
    // followed as the link it is. Never openAsset: its fallback hands the file to the operating
    // system, and a file PoseStudio was started WITH must not start another application.
    // The paths arrive absolute (takeLaunchArguments). Two paths, depending on the platform: the
    // viewport builds its renderer on the first expose, and on Windows that expose is delivered
    // synchronously inside mainWindow.show() above, so here the renderer already exists and the
    // imports run the ordinary interactive path (progress dialog and all). Where the expose
    // arrives later (other platforms), the importers queue the paths and drain them, in this
    // order, once the renderer is up — so the calls are safe either way. (A project file, and the
    // arguments of a restart that kept its scene, are the document's: DocumentActions takes those
    // and opens them after the imports.)
    const QStringList openWith = documents->takeLaunchArguments(QCoreApplication::arguments());
    for (const QString& arg : openWith) {
        if (pose::ImportFormats::isPoseFile(arg)) {
            // A pose file applies onto whichever figure was imported — through the viewport's own
            // queue, which holds it until the figure exists (the router's way asks for a figure
            // at once).
            viewport->loadPose(arg);
        } else {
            assetsTab->openWithinApp(arg);
        }
    }
    documents->openAtStartup();

    // The anonymous per-launch install ping (see installping.h): armed now, it fires a few
    // seconds into the session so it never competes with startup, and is a no-op in builds
    // without a signing key or when the user has switched it off. Owned by the main window, NOT
    // the application object — see scheduleAtStartup for why that distinction matters at exit.
    InstallPing::scheduleAtStartup(&mainWindow);
    // The update check (see updatecheck.h): a few seconds in, asks GitHub for the latest release
    // and prompts — with a link to its page — only when it is newer than this build and the user
    // has not skipped it. Same ownership rule as the ping.
    UpdateCheck::scheduleAtStartup(&mainWindow);

    // The developer levers that take a picture of a window and exit (POSESTUDIO_MANUAL_SHOT,
    // POSESTUDIO_LICENSE_SHOT, POSESTUDIO_WHATS_NEW[_SHOT]): shell/devlevers.h.
    DevLevers::arm(mainWindow);

    const int exitCode = app.exec();
    // The session ended by itself: said so in the log, whose marker goes — a session that leaves
    // its marker behind is read, at the next start, as one that did not.
    ErrorReporter::shutdown();
    AppLog::finish();
    return exitCode;
}
