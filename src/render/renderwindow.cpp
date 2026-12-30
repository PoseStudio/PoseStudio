// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderwindow.cpp
 * @brief The Render window: its construction, the three renders (Cycles, AI Enhance, Cartoon),
 *        Save and Copy, and the keys. See renderwindow.h; what the window SAYS — the status
 *        line, the Render button's state, Compare — is renderwindow_status.cpp.
 */

#include "renderwindow.h"

#include "constants.h"
#include "cyclespanel.h"
#include "enhancepanel.h"
#include "enhanceservice.h"
#include "enhancestage.h"
#include "monitorpanel.h"
#include "preferencesmanager.h"
#include "renderimageview.h"
#include "renderprefs.h"
#include "renderwindow_detail.h"
#include "resourcesampler.h"
#include "runmode.h"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDebug>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QRandomGenerator>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <exception>
#include <iterator>

namespace pose {

namespace {

/// The one Render window of the process (see RenderWindow::open).
QPointer<RenderWindow> g_window;

/// How often the Render button looks at the scene again while the window is shown, and how often
/// a Cartoon render waiting for its maps asks how many are left (milliseconds).
constexpr int kStampPollMs = 250;
constexpr int kCartoonMapsPollMs = 30;

/// THE KINDS OF FILE Save Image writes, in its dialog's order: the format's key (what is
/// remembered as the format used last), and the extension a name typed without one is given.
struct SaveKind {
    const char* key;
    const char* suffix;
};
const SaveKind kSaveKinds[] = {{"png", ".png"}, {"jpg", ".jpg"}, {"exr", ".exr"}};
constexpr int  kSaveKindCount = static_cast<int>(sizeof(kSaveKinds) / sizeof(kSaveKinds[0]));

/// The kind a file of @p suffix (no dot, any case) is; -1 for none Save Image offers.
int saveKindOf(const QString& suffix) {
    const QString lower = suffix.toLower();
    if (lower == QLatin1String("jpeg")) {
        return 1;
    }
    for (int i = 0; i < kSaveKindCount; ++i) {
        if (lower == QLatin1String(kSaveKinds[i].key)) {
            return i;
        }
    }
    return -1;
}

} // namespace

RenderWindow* RenderWindow::open(QWidget* owner) {
    if (g_window.isNull()) {
        g_window = new RenderWindow(owner);
    }
    if (g_window->isMinimized()) {
        g_window->setWindowState(g_window->windowState() & ~Qt::WindowMinimized);
    }
    g_window->show();
    g_window->raise();
    g_window->activateWindow();
    return g_window;
}

bool RenderWindow::isOpen() {
    return !g_window.isNull() && g_window->isVisible();
}

RenderWindow* RenderWindow::existing() {
    return g_window.data();
}

// =============================================================================================
// CONSTRUCTION
// =============================================================================================

RenderWindow::RenderWindow(QWidget* owner)
    : QWidget(owner, Qt::Window) {
    setObjectName(QStringLiteral("RenderWindow"));
    setProperty("testId", QStringLiteral("render.window"));
    setWindowTitle(tr("Render"));
    setAttribute(Qt::WA_DeleteOnClose, false); // (one window per app: hidden, not destroyed, on close)
    resize(1400, 860);
    m_engineInstalled = RenderSession::engineInstalled(); // (a folder listing: nothing is loaded)
    m_stage = m_session.enhanceStage();

    // The picture on the left and, on the right, the settings' tab column with the footer of
    // buttons under it — the main window's layout — over the status line.
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    m_split = new QSplitter(Qt::Horizontal, this);
    m_split->setObjectName(QStringLiteral("RenderSplitter"));
    m_split->setChildrenCollapsible(false);
    // The picture over the strip of the AI Enhance pass's results (shown once it has two).
    auto* pictureColumn = new QWidget(m_split);
    pictureColumn->setObjectName(QStringLiteral("RenderPictureColumn"));
    auto* pictureLayout = new QVBoxLayout(pictureColumn);
    pictureLayout->setContentsMargins(0, 0, 0, 0);
    pictureLayout->setSpacing(0);
    m_view = new RenderImageView(pictureColumn);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    pictureLayout->addWidget(m_view, 1);
    pictureLayout->addWidget(buildResultStrip());
    auto* side = new QWidget(m_split); // the tab column and its footer
    side->setObjectName(QStringLiteral("RenderSide"));
    auto* sideColumn = new QVBoxLayout(side);
    sideColumn->setContentsMargins(0, 0, 0, 0);
    sideColumn->setSpacing(0);
    m_tabs = new QTabWidget(side);
    m_tabs->setObjectName(QStringLiteral("RenderTabs"));
    m_tabs->setTabPosition(QTabWidget::West); // (the main window's side panel)
    m_tabs->setProperty("testId", QStringLiteral("render.tabs"));
    m_cycles = new CyclesPanel(this);
    m_enhance = new EnhancePanel(m_stage, this);
    // THE MONITOR (monitorpanel.h): the sampler is the window's — it reads whatever tab is in
    // front — and the tab draws what it has read. (The Cartoon tab is handed over later and goes
    // in before it: setCartoonPanel.)
    m_sampler = new ResourceSampler(this);
    m_monitor = new MonitorPanel(m_sampler, this);
    m_tabs->addTab(m_cycles, tr("Cycles"));
    m_tabs->addTab(m_enhance, tr("AI Enhance"));
    m_tabs->addTab(m_monitor, tr("Performance")); // ("Monitor" in code, Performance in what the user reads)
    sideColumn->addWidget(m_tabs, 1);
    m_footer = buildFooter();
    sideColumn->addWidget(m_footer);
    m_split->addWidget(pictureColumn);
    m_split->addWidget(side);
    m_split->setStretchFactor(0, 1);
    m_split->setStretchFactor(1, 0);
    m_split->setSizes({970, 430});
    outer->addWidget(m_split, 1);
    outer->addWidget(buildStatusBar());

    // The tab shown last (the Cartoon and Post Processing tabs once they are handed over:
    // setCartoonPanel, setPostPanel).
    const Tab tab = static_cast<Tab>(renderprefs::number(Constants::PREF_RENDER_TAB, 0, 0, static_cast<int>(Tab::Post)));
    if (tab != Tab::Cartoon && tab != Tab::Post) {
        showTab(tab);
    }
    m_footer->setVisible(currentTab() != Tab::Monitor);
    connectParts();

    // THE STAMP'S POLL: the scene changes in the main window, which tells this one nothing — four
    // times a second while this window is shown, the Render button looks again (syncRenderButton:
    // a few dozen numbers read off the scene).
    m_stampPoll = new QTimer(this);
    m_stampPoll->setInterval(kStampPollMs);
    connect(m_stampPoll, &QTimer::timeout, this, [this]() {
        syncPostLook();
        syncRenderButton();
    });
    // (A script's reading of the picture shown — `uivalue.render.picture.0`: the mean level,
    // 0-255, of its four corners; see refreshPicture. Never shown.)
    m_pictureProbe = new QWidget(this);
    m_pictureProbe->setProperty("testId", QStringLiteral("render.picture"));
    m_pictureProbe->setProperty("testValue", 0);
    m_pictureProbe->setFixedSize(0, 0);
    m_pictureProbe->hide();
    // … and a Cartoon render waiting for its maps asks how many are left (startCartoonRender).
    m_cartoonMapsPoll = new QTimer(this);
    m_cartoonMapsPoll->setInterval(kCartoonMapsPollMs);
    connect(m_cartoonMapsPoll, &QTimer::timeout, this, &RenderWindow::cartoonMapsTick);

    m_view->setHint(renderwindow::idleHint());
    showStatus();
    // The engine's devices, if this window is for a Cycles render — asked from the event loop, so
    // that whoever opened the window can first say which tab it is for (MenuManager::renderImage
    // brings the Cycles tab forward; a window opened on its Cartoon tab — Render → Cartoon
    // Settings…, or the tab shown last — never loads Cycles).
    QTimer::singleShot(0, this, [this] {
        if (currentTab() == Tab::Cycles) {
            m_cycles->ensureDevices();
            showStatus();
        }
    });
    // (The place is stored when the application quits with the window still open, too.)
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        if (isVisible()) {
            storeGeometryAndSplit();
        }
    });
}

// THE FOOTER under the tab column: what acts on the picture — Render, Compare (held: what the
// picture is compared with), Save Image — the buttons sharing the column's width, Render a
// little apart. A running render is stopped with Esc (keyPressEvent).
QWidget* RenderWindow::buildFooter() {
    auto* footer = new QWidget(this);
    footer->setObjectName(QStringLiteral("RenderFooter"));
    auto* bar = new QHBoxLayout(footer);
    bar->setContentsMargins(10, 10, 10, 10);
    bar->setSpacing(6);

    m_render = new QPushButton(tr("Render"), footer);
    m_render->setObjectName(QStringLiteral("RenderStartButton"));
    m_render->setProperty("testId", QStringLiteral("render.start"));
    bar->addWidget(m_render, 1);
    bar->addSpacing(10);

    m_compare = new QPushButton(tr("Compare"), footer);
    m_compare->setObjectName(QStringLiteral("RenderEnhanceButton"));
    m_compare->setProperty("testId", QStringLiteral("render.enhance.compare"));
    bar->addWidget(m_compare, 1);

    m_save = new QPushButton(tr("Save Image…"), footer);
    m_save->setObjectName(QStringLiteral("RenderSaveButton"));
    m_save->setToolTip(tr("Save the image: PNG or JPEG as shown, or EXR with the renderer's full linear range (Ctrl+S). "
                          "Ctrl+C copies it instead."));
    m_save->setProperty("testId", QStringLiteral("render.save"));
    bar->addWidget(m_save, 1);
    return footer;
}

// The status line: what the render is doing, the picture's zoom, the engine's name, the progress bar.
QWidget* RenderWindow::buildStatusBar() {
    auto* statusBar = new QWidget(this);
    statusBar->setObjectName(QStringLiteral("RenderStatusBar"));
    auto* statusLayout = new QHBoxLayout(statusBar);
    statusLayout->setContentsMargins(12, 6, 12, 6);
    statusLayout->setSpacing(12);
    m_statusText = new QLabel(statusBar);
    m_statusText->setObjectName(QStringLiteral("RenderStatusText"));
    // (The line takes the room there is and never asks for more: a long message must not widen the
    // window. What does not fit is in its tooltip: showStatus.)
    m_statusText->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_statusText->setMinimumWidth(0);
    m_zoomText = new QLabel(statusBar);
    m_zoomText->setObjectName(QStringLiteral("RenderEngineText"));
    m_zoomText->setToolTip(tr("The picture's zoom. Scroll over the picture to zoom, drag to move it, double-click for "
                              "actual size and back (F fits it, 1 is actual size)."));
    m_engineText = new QLabel(statusBar);
    m_engineText->setObjectName(QStringLiteral("RenderEngineText"));
    m_progress = new QProgressBar(statusBar);
    m_progress->setObjectName(QStringLiteral("RenderProgress"));
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(false);
    m_progress->setFixedWidth(220);
    m_progress->setFixedHeight(8);
    statusLayout->addWidget(m_statusText, 1);
    statusLayout->addWidget(m_zoomText);
    statusLayout->addWidget(m_engineText);
    statusLayout->addWidget(m_progress);
    return statusBar;
}

void RenderWindow::connectParts() {
    // The footer.
    connect(m_render, &QPushButton::clicked, this, &RenderWindow::startRender);
    connect(m_save, &QPushButton::clicked, this, &RenderWindow::saveImage);
    connect(m_compare, &QPushButton::pressed, this, [this] { holdCompare(1); });
    connect(m_compare, &QPushButton::released, this, [this] { holdCompare(0); });

    // The tabs: a setting changed is a render that would come out otherwise — the Render button
    // looks again; and Ctrl+Enter in a prompt box is Render AI.
    connect(m_cycles, &CyclesPanel::settingsChanged, this, &RenderWindow::syncRenderButton);
    connect(m_enhance, &EnhancePanel::settingsChanged, this, &RenderWindow::showStatus);
    connect(m_enhance, &EnhancePanel::renderRequested, this, &RenderWindow::startRender);
    connect(m_enhance, &EnhancePanel::variationsRequested, this, &RenderWindow::startVariations);
    connect(m_stage, &EnhanceStage::resultsChanged, this, &RenderWindow::refreshStrip);
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int) {
        const Tab tab = currentTab();
        renderprefs::put(Constants::PREF_RENDER_TAB, static_cast<int>(tab)); // (the tab the window opens on next time)
        if (tab == Tab::Cycles) {
            m_cycles->ensureDevices(); // (its Device list is the engine's: asked for now, once)
        }
        // (The Monitor renders nothing: the buttons that act on a render are put away there.)
        m_footer->setVisible(tab != Tab::Monitor);
        showStatus(); // (the Render button's caption and the engine named follow the tab)
    });
    // THE AI HELPER is a process of its own that comes and goes: the sampler is told which, at
    // each reading (a process id read off the service — nothing is started for it).
    connect(m_sampler, &ResourceSampler::sampled, this, [this] {
        const EnhanceService* service = EnhanceService::existing();
        m_sampler->setHelperProcess(service != nullptr ? service->helperProcessId() : 0);
    });

    // The picture.
    connect(m_view, &RenderImageView::zoomChanged, this, &RenderWindow::showZoom);
    connect(m_view, &QWidget::customContextMenuRequested, this, &RenderWindow::showPictureMenu);

    // The session.
    connect(&m_session, &RenderSession::imageChanged, this, &RenderWindow::refreshPicture);
    connect(&m_session, &RenderSession::statusChanged, this, &RenderWindow::showStatus);
    connect(&m_session, &RenderSession::ended, this, &RenderWindow::renderEnded);
}

void RenderWindow::setSources(Sources sources) {
    m_sources = std::move(sources);
    syncRenderButton();
}

bool RenderWindow::postPending() const {
    return m_sources.postSettings && m_session.canRelook() && !(m_sources.postSettings() == m_session.postSettings());
}

bool RenderWindow::applyPostToRender() {
    if (!m_sources.postSettings) {
        return false;
    }
    if (m_session.relook(m_sources.postSettings())) {
        return true;
    }
    // (No picture kept to make it from: the render shown is then one of other settings, and
    // Render makes a new one.)
    m_cyclesKeyOfRender.clear();
    return false;
}

void RenderWindow::syncPostLook() {
    if (busy() || !postPending() || m_stage->resultCount() > 0) {
        return;
    }
    applyPostToRender();
}

QString RenderWindow::postKey() const {
    QString key = QStringLiteral("|post");
    if (m_sources.postSettings) {
        const PostSettings post = m_sources.postSettings();
        for (const PostField& field : kPostFields) {
            key += QLatin1Char(':') + QString::number(static_cast<double>(post.*field.member), 'g', 6);
        }
        for (const PostColor& color : kPostColors) {
            const glm::vec3& c = post.*color.member;
            for (int i = 0; i < 3; ++i) {
                key += QLatin1Char(':') + QString::number(static_cast<double>(c[i]), 'g', 6);
            }
        }
        key += post.coloredGrain ? QStringLiteral(":c") : QStringLiteral(":m");
        key += QLatin1Char(':') + QString::fromStdString(post.lutPath);
    }
    return key;
}

void RenderWindow::setCartoonPanel(QWidget* panel) {
    if (panel == nullptr || m_cartoonPanel != nullptr) {
        return;
    }
    m_cartoonPanel = panel;
    {
        // In its place among the tabs — before the Monitor (reparented: the window owns it). The
        // tab in front stays in front: nothing is said of the tabs' numbers moving.
        const QSignalBlocker quiet(m_tabs);
        m_tabs->insertTab(static_cast<int>(Tab::Cartoon), panel, tr("Cartoon"));
    }
    // The tab shown last, now that every tab is there (the constructor could not show the Cartoon
    // tab before it existed).
    if (renderprefs::number(Constants::PREF_RENDER_TAB, 0, 0, static_cast<int>(Tab::Post)) == static_cast<int>(Tab::Cartoon)) {
        showTab(Tab::Cartoon);
    }
}

void RenderWindow::setPostPanel(QWidget* panel) {
    if (panel == nullptr || m_postPanel != nullptr) {
        return;
    }
    m_postPanel = panel;
    {
        // Before the Monitor, after the kinds of render (the Cartoon tab, handed over before or
        // after this one, goes in at its own place: third).
        const QSignalBlocker quiet(m_tabs);
        m_tabs->insertTab(m_tabs->indexOf(m_monitor), panel, tr("Post Processing"));
    }
    if (renderprefs::number(Constants::PREF_RENDER_TAB, 0, 0, static_cast<int>(Tab::Post)) == static_cast<int>(Tab::Post)) {
        showTab(Tab::Post);
    }
}

QWidget* RenderWindow::pageOf(Tab tab) const {
    switch (tab) {
    case Tab::Cycles: return m_cycles;
    case Tab::Enhance: return m_enhance;
    case Tab::Cartoon: return m_cartoonPanel;
    case Tab::Monitor: return m_monitor;
    case Tab::Post: return m_postPanel;
    }
    return nullptr;
}

void RenderWindow::showTab(Tab tab) {
    // (By the page, not the number: the Cartoon tab is handed over after the others are made.)
    QWidget* const page = pageOf(tab);
    if (page != nullptr && m_tabs->indexOf(page) >= 0) {
        m_tabs->setCurrentWidget(page);
    }
}

RenderWindow::Tab RenderWindow::currentTab() const {
    const QWidget* const page = m_tabs != nullptr ? m_tabs->currentWidget() : nullptr;
    for (const Tab tab : {Tab::Enhance, Tab::Cartoon, Tab::Monitor, Tab::Post}) {
        if (page != nullptr && page == pageOf(tab)) {
            return tab;
        }
    }
    return Tab::Cycles;
}

RenderWindow::Engine RenderWindow::renderEngine() const {
    // (The Cartoon tab's Render renders its settings; Render AI's pass is for a Cycles render.
    // The Post Processing tab's Render makes again the KIND of picture that is shown — its
    // settings are every picture's — and a Cycles render where none is, if the copy has Cycles.)
    switch (currentTab()) {
    case Tab::Cartoon: return Engine::Cartoon;
    case Tab::Post: return ((m_session.hasImage() && m_session.cartoon()) || !m_engineInstalled) ? Engine::Cartoon : Engine::Cycles;
    default: return Engine::Cycles;
    }
}

bool RenderWindow::busy() const {
    return m_session.running() || m_stage->running() || m_aiPending || m_cartoonPending;
}

QSize RenderWindow::viewportSize() const {
    return m_sources.viewportSize ? m_sources.viewportSize() : QSize();
}

// THE WINDOW'S PLACE and the tab column's width are kept from one opening to the next (and one
// run of the application to the next): stored when the window is hidden, applied at its first show.
void RenderWindow::restoreGeometryAndSplit() {
    const QByteArray geometry = QByteArray::fromBase64(renderprefs::text(Constants::PREF_RENDER_WINDOW_GEOMETRY).toLatin1());
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry); // (Qt puts a window whose screen has gone back on one that is there)
    }
    const QByteArray split = QByteArray::fromBase64(renderprefs::text(Constants::PREF_RENDER_WINDOW_SPLIT).toLatin1());
    if (!split.isEmpty()) {
        m_split->restoreState(split);
    }
}

void RenderWindow::storeGeometryAndSplit() {
    renderprefs::put(Constants::PREF_RENDER_WINDOW_GEOMETRY, QString::fromLatin1(saveGeometry().toBase64()));
    renderprefs::put(Constants::PREF_RENDER_WINDOW_SPLIT, QString::fromLatin1(m_split->saveState().toBase64()));
}

// =============================================================================================
// THE RENDERS
// =============================================================================================

void RenderWindow::renderScene() {
    if (busy()) {
        return; // (what runs is left to run: Esc stops it)
    }
    if (m_engineInstalled) {
        showTab(Tab::Cycles);
        startCyclesRender();
    } else {
        showTab(Tab::Cartoon); // (a copy without Cycles: the renderer it has)
        startCartoonRender();
    }
}

void RenderWindow::renderCartoonScene() {
    if (busy()) {
        return;
    }
    showTab(Tab::Cartoon);
    startCartoonRender();
}

void RenderWindow::startRender() {
    if (busy() || renderShown()) {
        return; // (the button is greyed meanwhile; F12 and Ctrl+Enter here do nothing either)
    }
    // A CYCLES RENDER OF THE SCENE AS IT IS, shown with other post processing than the scene's
    // now (the AI Enhance pass held results of it, so the change was not applied by itself:
    // syncPostLook): Render gives it the post processing — no new render.
    const auto cyclesRender = [this]() {
        if (!m_session.cartoon() && m_session.status().state == renderapi::State::Finished && m_cyclesKeyOfRender == cyclesKey() &&
            postPending() && applyPostToRender()) {
            showStatus();
            return;
        }
        startCyclesRender();
    };
    switch (currentTab()) {
    case Tab::Enhance: startAiRender(); break;
    case Tab::Cartoon: startCartoonRender(); break;
    case Tab::Cycles: cyclesRender(); break;
    case Tab::Monitor: break; // (it renders nothing: its tab has no Render button either)
    case Tab::Post:
        if (renderEngine() == Engine::Cartoon) {
            startCartoonRender();
        } else {
            cyclesRender();
        }
        break;
    }
}

bool RenderWindow::startCyclesRender() {
    m_cycles->ensureDevices(); // (the engine loaded, its devices listed, the stored one chosen: at the latest here)
    QString error;
    if (RenderSession::engine(&error) == nullptr) {
        showStatus();
        QMessageBox::information(this, tr("Render"),
                                 (m_engineInstalled ? tr("The Cycles render engine is installed but could not be used.\n\n%1\n\n"
                                                         "A Cartoon render needs none: the Cartoon tab makes one.")
                                                    : tr("This copy of PoseStudio has no Cycles render engine.\n\n%1\n\n"
                                                         "A Cartoon render needs none: the Cartoon tab makes one."))
                                     .arg(error));
        return false;
    }
    // THE CAPTURE poses every mesh on the processor, paints the overlays into their maps and
    // displaces the zones that ask for it — a moment for a prop, seconds for a heavy scene — on
    // this thread: the status line says so first (repainted now: nothing else is until it is
    // done), under the busy pointer.
    std::shared_ptr<RenderSceneHolder> scene;
    {
        m_statusText->setText(tr("Capturing the scene…"));
        m_statusText->repaint();
        const renderwindow::BusyPointer busyPointer;
        scene = m_sources.captureScene ? m_sources.captureScene() : nullptr;
    }
    if (!scene) {
        showStatus(); // (the status line back to what the session says)
        QMessageBox::information(this, tr("Render"), tr("The viewport is not ready to be rendered yet."));
        return false;
    }
    if (scene->scene().meshCount == 0 && scene->skippedSplatScenes() == 0) {
        showStatus();
        QMessageBox::information(this, tr("Render"), tr("The scene is empty. Import a figure or a model to render it."));
        return false;
    }
    m_skippedSplats = scene->skippedSplatScenes();
    // The key the render is made at: the scene as captured (nothing of it moves between the
    // capture and here), with the tab's settings.
    const QString             key = cyclesKey();
    const RenderSceneHolder::View view = scene->view();
    const RenderOptions       options = m_cycles->options(QSize(view.width, view.height));
    m_cycles->store();

    const QString rendering = tr("Rendering…");
    m_view->setImage(QImage());
    m_view->setHint(rendering);
    m_view->repaint();
    bool started = false;
    {
        // (Starting ends a render this one replaces — which waits for the engine's thread — and
        // draws a splat scene's layers at the render's size: still this thread's work.)
        const renderwindow::BusyPointer busyPointer;
        started = m_session.start(scene, options, &error);
    }
    if (started) {
        m_cyclesKeyOfRender = key;
        // (Said again: a running render this one replaces ends on the way, and one that had no
        // picture yet puts its own word in the picture area as it does.)
        m_view->setHint(rendering);
    } else {
        // (What the session still holds — an earlier render's picture, if the engine was never
        // reached — is what Save Image would save: the view shows it again.)
        refreshPicture();
        m_view->setHint(tr("The render could not start."));
        QMessageBox::warning(this, tr("Render"), tr("The render could not start.\n\n%1").arg(error));
    }
    showStatus();
    return started;
}

void RenderWindow::startAiRender(int variations) {
    if (!EnhancePanel::helperPresent()) {
        return;
    }
    m_enhance->takeBoxes(); // (what the boxes hold is what the pass runs with)
    // The model first: a standard model that is not on this computer is offered for download, and
    // Render AI goes on once it is here.
    if (!m_enhance->wantedDownload().isEmpty() && !m_enhance->offerDownload()) {
        showStatus();
        return;
    }
    // THE CARD (enhancememory.h): a model that will not fit the chosen device even fitted to it is
    // asked about before anything is rendered or loaded — the processor, Render AI anyway, or not.
    if (!m_enhance->confirmMemory()) {
        showStatus();
        return;
    }
    // A finished Cycles render shown (the pass holds it) of the scene as it is, with the Cycles
    // tab's settings as they are: the pass runs on it.
    if (m_stage->hasPicture() && !m_session.cartoon() && m_cyclesKeyOfRender == cyclesKey() && (!postPending() || applyPostToRender())) {
        // (… given the scene's post processing first, where that has changed since: the pass
        // works on the picture with its post processing.)
        runEnhancePass(variations);
        showStatus();
        return;
    }
    // None shown — nothing yet, a Cartoon picture, a render that was stopped, a render of the
    // scene as it was before a change: one is made first, with the Cycles tab's settings, and the
    // pass runs once it has finished (renderEnded).
    m_aiPending = true;
    m_aiVariations = variations;
    if (!startCyclesRender()) {
        m_aiPending = false;
    }
    showStatus();
}

void RenderWindow::runEnhancePass(int variations) {
    m_enhance->takeBoxes(); // (what the boxes hold now: they may have been typed in while the render ran)
    if (variations <= 1) {
        m_stage->run(enhanceKey());
        return;
    }
    // MAKE 4: the seed taken from the box, then seeds picked at random (none twice).
    QVector<qint64> seeds{m_stage->settings().seed};
    QStringList     tags{enhanceKeyFor(seeds.front())};
    while (seeds.size() < variations) {
        const qint64 seed = static_cast<qint64>(QRandomGenerator::global()->generate()); // (32 bits: the seeds' range)
        if (!seeds.contains(seed)) {
            seeds.push_back(seed);
            tags.push_back(enhanceKeyFor(seed));
        }
    }
    m_stage->runVariations(seeds, tags);
}

void RenderWindow::startCartoonRender() {
    if (!m_sources.renderCartoon) {
        QMessageBox::information(this, tr("Render"), tr("The viewport is not ready to be rendered yet."));
        return;
    }
    m_cycles->store();
    m_skippedSplats = 0;
    m_cartoonClock.start(); // (the time said is the whole of it: the maps' making and the drawing)
    // A render still running is the one being replaced: it ends FIRST (as a Cycles render ends
    // the one before it), so that it does not hold the graphics card through the drawing.
    m_session.stop();
    // THE MAPS FIRST (renderwindow.h: A CARTOON RENDER WAITS FOR ITS MAPS): the viewport is asked
    // to make the cartoon maps the scene lacks, in the background; while any is left the render
    // waits, the status line counting them through.
    const int lacking = m_sources.cartoonMaps ? m_sources.cartoonMaps(/*start=*/true) : 0;
    if (lacking > 0) {
        m_cartoonPending = true;
        m_cartoonMapsTotal = lacking;
        // (The picture shown stays while the maps are made — it is still what Save Image saves and
        // Compare compares; the status line, the title and the greyed button say what is going
        // on. With no picture yet, the picture area says it.)
        m_view->setHint(tr("Making the cartoon maps…"));
        m_cartoonMapsPoll->start();
        showStatus();
        return;
    }
    drawCartoonRender();
}

void RenderWindow::cartoonMapsTick() {
    if (!m_cartoonPending) {
        m_cartoonMapsPoll->stop();
        return;
    }
    const int lacking = m_sources.cartoonMaps ? m_sources.cartoonMaps(/*start=*/false) : 0;
    if (lacking > 0) {
        m_cartoonMapsTotal = qMax(m_cartoonMapsTotal, lacking); // (a model imported meanwhile brings more)
        showStatus();
        return;
    }
    m_cartoonMapsPoll->stop();
    m_cartoonPending = false;
    drawCartoonRender();
}

void RenderWindow::drawCartoonRender() {
    // THE CARD: the AI Enhance pass's helper may hold gigabytes of it, and a large Cartoon render
    // is drawn at several times its size — room is made as for a Cycles render (the helper told to
    // quit unless its model takes little of the card: makeRoomForRender).
    if (EnhanceService* service = EnhanceService::existing()) {
        service->makeRoomForRender(tr("A render started."));
    }
    const QSize asked = m_cycles->renderSize(viewportSize());
    int         width = asked.width();
    int         height = asked.height();
    RenderSession::clampSize(width, height); // (the largest picture a render of either kind is made at)
    // The picture is made in one go by the viewport's renderer (a moment, a second at the
    // largest sizes): the busy pointer says so, and the window's own controls take no click
    // meanwhile.
    m_view->setImage(QImage());
    m_view->setHint(tr("Rendering…"));
    m_view->repaint();
    CartoonPicture picture;
    QString        error;
    bool           made = false;
    try {
        const renderwindow::BusyPointer busyPointer;
        made = m_sources.renderCartoon(width, height, m_cycles->transparent(), picture, &error);
        if (made) {
            if (m_cartoonClock.isValid()) {
                picture.seconds = static_cast<double>(m_cartoonClock.nsecsElapsed()) * 1.0e-9;
            }
            if (!m_session.showPicture(std::move(picture))) {
                made = false;
                error = tr("The renderer returned no picture.");
            }
        }
    } catch (const std::exception&) {
        // (The picture's buffers are its size in floats, several of them at once.)
        made = false;
        error = tr("There is not enough memory for a picture of %1 × %2 pixels.").arg(width).arg(height);
    }
    if (made) {
        // (Read after the drawing: the cartoon maps made for it are no change of the scene.)
        m_cartoonKeyOfPicture = cartoonKey();
    } else {
        // The session holds what it held — an earlier render's picture, or none — and that is
        // what Save Image saves: the view shows it again, under its own status line.
        refreshPicture();
        m_view->setHint(tr("The render could not be made."));
        QMessageBox::warning(this, tr("Render"), tr("The Cartoon render could not be made.\n\n%1").arg(error));
    }
    showStatus();
}

bool RenderWindow::stopRender() {
    if (m_cartoonPending) {
        // (The maps go on being made in the background: the next Render Cartoon finds them there.)
        m_cartoonPending = false;
        m_cartoonMapsPoll->stop();
        refreshPicture();
        m_view->setHint(renderwindow::idleHint());
        showStatus();
        return true;
    }
    if (!m_session.running()) {
        // The AI Enhance pass is the render's last step: Esc ends it too (the picture shown stays
        // as it was) — and a Render AI about to run its pass on the render just finished.
        if (m_stage->running() || m_aiPending) {
            m_aiPending = false;
            m_stage->stop();
            showStatus();
            return true;
        }
        return false;
    }
    // Stopping waits until the engine's thread has ended (Engine::cancel returns only then, so
    // that nothing of the engine still reads the scene): at once while it renders, seconds while
    // it is still creating its device or loading the scene. The status line says what the wait is.
    m_statusText->setText(tr("Stopping…"));
    m_statusText->repaint();
    const renderwindow::BusyPointer busyPointer;
    m_session.stop(); // (statusChanged then puts the outcome in the status line)
    return true;
}

void RenderWindow::renderEnded() {
    // A render that ended before its first pixels — it failed while loading, or was stopped
    // there — leaves the picture area showing its hint, which said "Rendering…": it says what
    // happened instead (the status line has the reason).
    if (!m_session.hasImage()) {
        m_view->setHint(m_session.status().state == renderapi::State::Failed ? tr("The render failed.") : renderwindow::idleHint());
    }
    const bool finished = m_session.status().state == renderapi::State::Finished;
    // RENDER AI's Cycles render has ended: the pass runs on it if it finished (the session
    // handed it to the pass before saying so) — from the event loop, not from inside the
    // session's own ending — and is dropped if it failed or was stopped.
    if (m_aiPending) {
        if (finished && m_stage->hasPicture()) {
            QTimer::singleShot(0, this, [this] {
                if (!m_aiPending) {
                    return; // (Esc in the moment between: nothing runs)
                }
                m_aiPending = false;
                runEnhancePass(m_aiVariations);
                m_aiVariations = 1;
                showStatus();
            });
        } else {
            m_aiPending = false;
        }
    } else if (finished && !m_session.cartoon() && !isActiveWindow() && !RunMode::isolated()) {
        // A render that took long enough for the user to go elsewhere: the taskbar says it is done.
        QApplication::alert(this);
    }
    showStatus();
}

// =============================================================================================
// SAVE AND COPY
// =============================================================================================

QString RenderWindow::suggestedSavePath() const {
    const QString folder = PreferencesManager::instance().rememberedDirectory(
        Constants::PREF_LAST_RENDER_DIR, QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));
    const int     kind = qMax(0, saveKindOf(renderprefs::text(Constants::PREF_RENDER_SAVE_FORMAT)));
    const QString suffix = QLatin1String(kSaveKinds[kind].suffix);
    // "render.png", then "render 2.png", "render 3.png" …: the first that names no file — so a
    // second render saved does not begin with a question about replacing the first.
    const QDir dir(folder);
    QString    name = tr("render") + suffix;
    for (int n = 2; dir.exists(name) && n < 10000; ++n) {
        name = tr("render %1").arg(n) + suffix;
    }
    return dir.filePath(name);
}

void RenderWindow::saveImage() {
    if (!m_session.hasImage()) {
        return;
    }
    // The kinds of file, in the dialog's order (kSaveKinds'); the one used last is the one offered.
    const QString filters[kSaveKindCount] = {tr("PNG image (*.png)"), tr("JPEG image (*.jpg *.jpeg)"),
                                             tr("OpenEXR image, linear (*.exr)")};
    const QString suggested = suggestedSavePath();
    QString       filter = filters[qMax(0, saveKindOf(QFileInfo(suggested).suffix()))];
    QString       path = QFileDialog::getSaveFileName(this, tr("Save Image"), suggested,
                                                      QStringList(std::begin(filters), std::end(filters)).join(QStringLiteral(";;")),
                                                      &filter);
    if (path.isEmpty()) {
        return;
    }
    // The file's kind is read off its extension (RenderSession::save). Windows' own dialog adds
    // the chosen filter's to a name typed without one; Qt's dialog and some desktops' do not —
    // there the name arrives bare, and is completed here (never doubled: only a name with NO
    // extension is touched).
    if (QFileInfo(path).suffix().isEmpty()) {
        int kind = 0;
        for (int i = 0; i < kSaveKindCount; ++i) {
            if (filter == filters[i]) {
                kind = i;
            }
        }
        path += QLatin1String(kSaveKinds[kind].suffix);
    }
    QString error;
    bool    saved = false;
    {
        const renderwindow::BusyPointer busyPointer; // (a large OpenEXR file is over a hundred megabytes to encode)
        saved = m_session.save(path, &error);
    }
    if (!saved) {
        QMessageBox::warning(this, tr("Save Image"), tr("The image could not be saved.\n\n%1").arg(error));
        return;
    }
    // (Remembered once the file is written: the folder, and the kind the next save offers.)
    renderprefs::put(Constants::PREF_LAST_RENDER_DIR, QFileInfo(path).absolutePath());
    const int kind = saveKindOf(QFileInfo(path).suffix());
    if (kind >= 0) {
        renderprefs::put(Constants::PREF_RENDER_SAVE_FORMAT, QString::fromLatin1(kSaveKinds[kind].key));
    }
    m_statusText->setText(tr("Saved %1").arg(QDir::toNativeSeparators(path)));
}

void RenderWindow::copyImage() {
    if (!m_session.hasImage()) {
        return;
    }
    // WHAT IS SHOWN is copied — the AI Enhance pass's picture when it is the one shown — as an
    // 8-bit picture with its alpha.
    const QImage picture = m_session.image();
    if (RunMode::isolated()) {
        // (A scripted run leaves the user's clipboard alone: it says what it would copy.)
        qInfo().noquote() << "[render] the picture copied:" << picture.width() << "x" << picture.height();
    } else {
        QGuiApplication::clipboard()->setImage(picture);
    }
    m_statusText->setText(tr("Copied the picture (%1 × %2)").arg(picture.width()).arg(picture.height()));
}

// The picture's right-click menu: what the keys do, where a mouse finds it.
void RenderWindow::showPictureMenu(const QPoint& at) {
    QMenu          menu(this);
    const bool     picture = m_session.hasImage();
    QAction* const copy = menu.addAction(tr("Copy Image\tCtrl+C"));
    QAction* const save = menu.addAction(tr("Save Image…\tCtrl+S"));
    menu.addSeparator();
    QAction* const fit = menu.addAction(tr("Zoom to Fit\tF"));
    QAction* const actual = menu.addAction(tr("Actual Size\t1"));
    for (QAction* action : {copy, save, fit, actual}) {
        action->setEnabled(picture);
    }
    fit->setEnabled(picture && !m_view->fitted());
    const QAction* chosen = menu.exec(m_view->mapToGlobal(at));
    if (chosen == copy) {
        copyImage();
    } else if (chosen == save) {
        saveImage();
    } else if (chosen == fit) {
        m_view->zoomToFit();
    } else if (chosen == actual) {
        m_view->zoomActual();
    }
}

// =============================================================================================
// THE KEYS, AND THE WINDOW'S OWN EVENTS
// =============================================================================================

QString RenderWindow::cyclesKey() const {
    return QStringLiteral("cycles|%1|%2").arg(m_sources.renderStamp ? m_sources.renderStamp(false) : 0).arg(m_cycles->cyclesKey());
}

QString RenderWindow::cartoonKey() const {
    return QStringLiteral("cartoon|%1|%2").arg(m_sources.renderStamp ? m_sources.renderStamp(true) : 0).arg(m_cycles->imageKey());
}

QString RenderWindow::enhanceKeyFor(qint64 seed) const {
    return m_enhance->settingsKeyWithSeed(seed) +
           (m_stage != nullptr && m_stage->runsInTilesNow() ? QStringLiteral("|tiles") : QStringLiteral("|whole")) + postKey();
}

QString RenderWindow::enhanceKey() const {
    // (… and whether the pass would be made in tiles: "Full resolution" switched on a render too
    // small to tile is no other picture.)
    // (… and the scene's post processing: the pass works on the render with it.)
    return m_enhance->settingsKey() + (m_stage != nullptr && m_stage->runsInTilesNow() ? QStringLiteral("|tiles") : QStringLiteral("|whole")) +
           postKey();
}

void RenderWindow::showEvent(QShowEvent* event) {
    if (!m_geometryRestored) {
        m_geometryRestored = true;
        restoreGeometryAndSplit();
    }
    QWidget::showEvent(event);
    m_stampPoll->start();
    syncPostLook();
    syncRenderButton();
    syncMonitor();
}

// THE MONITOR'S SAMPLER reads while there is something to watch: the window shown, or a render
// going on with it hidden (a scripted render; closing the window stops its own). Otherwise it is stopped —
// no thread, nothing read. And what the window starts and ends is marked on the graphs.
void RenderWindow::syncMonitor() {
    if (m_sampler == nullptr) {
        return;
    }
    const bool wanted = isVisible() || busy();
    if (wanted && !m_sampler->running()) {
        m_sampler->start();
    } else if (!wanted && m_sampler->running()) {
        m_sampler->stop();
    }
    const bool cycles = m_session.running();
    if (cycles != m_markedCycles) {
        m_markedCycles = cycles;
        m_sampler->mark(cycles ? tr("Cycles") : tr("done"), cycles);
        if (!cycles) {
            // (For the log: what a render took, to compare two runs by.)
            qInfo().noquote() << "[render] the Cycles render ended after" << QString::number(m_session.status().seconds, 'f', 2) << "s";
        }
    }
    const bool enhance = m_stage->running();
    if (enhance != m_markedEnhance) {
        m_markedEnhance = enhance;
        m_sampler->mark(enhance ? tr("AI") : tr("done"), enhance);
    }
}

void RenderWindow::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    m_stampPoll->stop();
    syncMonitor();
    storeGeometryAndSplit();
    if (m_compareKeyHeld) {
        m_compareKeyHeld = false; // (the key's release goes to another window)
        holdCompare(0);
    }
}

void RenderWindow::keyPressEvent(QKeyEvent* event) {
    // (A key held repeats: only the press itself counts, for every key here.)
    if (event->isAutoRepeat()) {
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape) {
        // Esc stops what is running — a Cycles render, else the AI Enhance pass, else a wait for
        // cartoon maps — and closes the window when nothing is.
        if (!stopRender()) {
            close();
        }
        return;
    }
    if (event->matches(QKeySequence::Save)) {
        saveImage();
        return;
    }
    if (event->matches(QKeySequence::Copy)) {
        copyImage();
        return;
    }
    // UNDO AND REDO are the scene's (the Cartoon tab's edits are, and a pose's): the main window's
    // shortcuts are matched only while IT is active, so with this window in front the keys arrive
    // here — and are passed on. (A text box that has the focus keeps its own.)
    if (event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo)) {
        if (m_sources.undo) {
            m_sources.undo(event->matches(QKeySequence::Redo));
        }
        return;
    }
    if (event->modifiers() == Qt::NoModifier || event->modifiers() == Qt::KeypadModifier) {
        switch (event->key()) {
        case Qt::Key_F12:
            // The key the window's own button and idle hint name. Render → Render Image's shortcut
            // is the MAIN window's, so with this window in front the key arrives here and nowhere else.
            startRender();
            return;
        case Qt::Key_C:
            if (comparable() != 0) {
                m_compareKeyHeld = true;
                holdCompare(1);
            }
            return;
        case Qt::Key_F:
        case Qt::Key_0:
            m_view->zoomToFit();
            return;
        case Qt::Key_1:
            m_view->zoomActual();
            return;
        case Qt::Key_Plus:
        case Qt::Key_Equal:
            m_view->zoomStep(1);
            return;
        case Qt::Key_Minus:
            m_view->zoomStep(-1);
            return;
        default:
            break;
        }
    }
    QWidget::keyPressEvent(event);
}

void RenderWindow::keyReleaseEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_C && !event->isAutoRepeat() && m_compareKeyHeld) {
        m_compareKeyHeld = false;
        holdCompare(0);
        return;
    }
    QWidget::keyReleaseEvent(event);
}

void RenderWindow::closeEvent(QCloseEvent* event) {
    // CLOSING ENDS AND CLEARS THE RENDER (the user, 2026-12-29): a Cycles render that runs is
    // stopped, the AI Enhance pass ended and its results let go, a Render AI waiting for its
    // Cycles render and a Cartoon render waiting for its maps dropped, and every picture the
    // session holds forgotten — so that the window opened again starts BLANK, and renders the
    // scene as it is then (MenuManager::renderImage). (Until 2026-12-29 a render went on behind a
    // closed window and was shown again when it was reopened.) A prompt or a seed typed and never
    // rendered with is kept for next time.
    m_enhance->takeBoxes();
    m_aiPending = false;
    if (m_cartoonPending) {
        m_cartoonPending = false; // (the maps go on being made in the background, as after Esc)
        m_cartoonMapsPoll->stop();
    }
    if (m_session.running()) {
        // (Stopping waits for the engine's thread, seconds while it still loads the scene.)
        m_statusText->setText(tr("Stopping…"));
        m_statusText->repaint();
        const renderwindow::BusyPointer busyPointer;
        m_session.clear();
    } else {
        m_session.clear();
    }
    m_cyclesKeyOfRender.clear();
    m_cartoonKeyOfPicture.clear();
    m_view->setHint(renderwindow::idleHint());
    refreshPicture();
    showStatus();
    event->accept();
}

} // namespace pose
