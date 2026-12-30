// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderwindow.h
 * @brief The Render window (Render → Render Image, F12): a production render of the scene as
 *        the viewport shows it, appearing as it renders — by Cycles, the path tracer (a plugin);
 *        enhanced by the AI Enhance pass; or drawn by the cartoon renderer, the viewport's own —
 *        looked at closely, compared, copied and saved.
 *
 * THE LAYOUT IS THE MAIN WINDOW'S: the picture on the left (renderimageview.h: fitted, or zoomed
 * and panned) and, on the right, a column of TABS, each a properties tab built from the main
 * window's builders (rendertabpage.h):
 *   - CYCLES      cyclespanel.h — Samples, Device, Denoise; the picture's Size and transparency
 *                 (every kind of render's);
 *   - AI ENHANCE  enhancepanel.h — the model, the LoRAs, Strength, seed, the prompt: what the
 *                 AI Enhance pass is run with;
 *   - CARTOON     properties/toonpanel.h — the cartoon renderer's settings. The shell hands it
 *                 over (setCartoonPanel), since it needs the viewport this window does not know;
 *   - MONITOR     monitorpanel.h — what the computer is doing meanwhile, as graphs: the
 *                 processor, the memory, a graphics card's load and memory. It has no render of
 *                 its own.
 * A FOOTER under the tab column holds what acts on the picture — Render, Compare, Save Image —
 * hidden while the Performance tab is in front; the status line runs under the picture and the
 * column both.
 *
 * THE MONITOR'S READINGS ARE TAKEN WHATEVER TAB IS IN FRONT (monitor/resourcesampler.h, on a
 * thread of its own): while this window is shown, and while anything renders with it closed —
 * so the graphs have no gap for the time another tab was looked at. Closed with nothing
 * rendering, nothing is read (syncMonitor).
 *
 * THIS CLASS IS THE SHELL: it owns the session (rendersession.h) and decides what a press of
 * Render does. The tabs hold the settings and say when they change; the window asks them for a
 * render's options and for the KEY of what they hold.
 *
 * THE RENDER BUTTON FOLLOWS THE TAB IN FRONT: on the Cycles tab it makes a Cycles render
 * ("Render"); on the AI Enhance tab it runs the AI Enhance pass ("Render AI") on the Cycles
 * render shown, rendering one first with the Cycles tab's settings when the picture shown is
 * none or not of the scene as it is; on the Cartoon tab it makes a Cartoon render ("Render
 * Cartoon"). It is greyed while anything renders — Esc stops it — AND ONCE WHAT IT WOULD MAKE IS
 * SHOWN: a render finished, of the scene as it still is, with the settings it still has — until
 * the scene changes (a pose, a material, the lighting, the camera: the viewport's render stamp,
 * read four times a second), a setting does, or another tab, which makes another kind of
 * picture, is in front.
 *
 * A CARTOON RENDER WAITS FOR ITS MAPS (2026-12-14). The cartoon renderer redraws every texture
 * as a cartoon map (scene/toonmap.h), a third of a second and more each, a dozen a character —
 * and made inside the render, as they were, they froze the window for seconds with no word
 * (the viewport is seldom in its Cartoon Shaded mode since the Cartoon tab moved here, so no map
 * had been made). Render Cartoon now has the viewport make them in the BACKGROUND, says how many
 * are left in the status line with a progress bar, and draws the picture when none is; Esc
 * stops the wait.
 *
 * COMPARE, held (the button, or the C key), shows what the picture is compared with: before the
 * AI Enhance pass, the Cycles render as it was; for a Cartoon render, the same view as the
 * viewport's PBR Shaded mode draws it, made with the Cartoon render.
 *
 * THE MAIN WINDOW'S RENDER (Render → Render Image, F12 there, the viewport strip's Render
 * button: renderScene) is always a fresh render of the scene as it is: the window opens on its
 * Cycles tab and renders. A copy without the Cycles engine opens on the Cartoon tab and makes a
 * Cartoon render.
 *
 * THE KEYS, with this window active: F12 Render (nothing on the Performance tab, which has no
 * Render button either); Esc stops what runs, and closes the window
 * when nothing does; Ctrl+S Save Image; Ctrl+C copies the picture; C held compares; F fits the
 * picture, 1 shows it at actual size, + and − zoom; Ctrl+Z / Ctrl+Y undo and redo in the SCENE
 * (the Cartoon tab's edits are the scene's: the main window's shortcuts do not reach this
 * window).
 *
 * One per process (RenderWindow::open), a window of its own owned by the main window, like the
 * User Manual: the viewport stays free, and posing goes on while a Cycles render runs — the
 * render is of the scene as it stood when Render was pressed (RenderSession holds that
 * snapshot). The window knows nothing of the viewport: it is given functions (Sources) by the
 * shell, MenuManager::openRenderWindow.
 *
 * THREE TRANSLATION UNITS: renderwindow.cpp (construction, the three renders, Save, the keys),
 * renderwindow_status.cpp (what the window SAYS: the status line, the Render button, Compare) and
 * renderwindow_results.cpp (the AI Enhance pass's results: the strip under the picture, Make 4).
 */

#ifndef RENDERWINDOW_H
#define RENDERWINDOW_H

#include "rendersession.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QSize>
#include <QString>
#include <QVector>
#include <QWidget>

#include <cstdint>
#include <functional>
#include <memory>

class QLabel;
class QProgressBar;
class QPushButton;
class QSplitter;
class QTabWidget;
class QTimer;
class QToolButton;

namespace pose {

class CyclesPanel;
class EnhancePanel;
class EnhanceStage;
class MonitorPanel;
class RenderImageView;
class ResourceSampler;

class RenderWindow : public QWidget {
    Q_OBJECT

public:
    /// WHAT THE WINDOW ASKS OF THE VIEWPORT, as functions the shell hands it (setSources) — any
    /// may be unset, and the window then says the viewport is not ready.
    struct Sources {
        /// The scene captured for an engine (ViewportWidget::captureRenderScene); null while the
        /// viewport has no renderer.
        std::function<std::shared_ptr<RenderSceneHolder>()> captureScene;
        /// A Cartoon render of the scene at a size (ViewportWidget::renderCartoon).
        std::function<bool(int width, int height, bool transparent, CartoonPicture& out, QString* error)> renderCartoon;
        /// How many cartoon maps a Cartoon render still lacks; with @p start, the viewport is
        /// asked to make them in the background (ViewportWidget::cartoonMapsForRender).
        std::function<int(bool start)> cartoonMaps;
        /// The viewport's own size in pixels (the Size picker's "Viewport Size").
        std::function<QSize()> viewportSize;
        /// What a render of the scene would show, as a number that changes when anything it reads
        /// does (ViewportWidget::renderStamp); with @p cartoon, the cartoon settings too.
        std::function<std::uint64_t(bool cartoon)> renderStamp;
        /// Undo (@p redo false) or redo in the scene (ViewportWidget::undo / redo).
        std::function<void(bool redo)> undo;
        /// The scene's post processing as it stands (ViewportWidget::postSettings): a finished
        /// Cycles render shown is given it without rendering again (syncPostLook).
        std::function<PostSettings()> postSettings;
    };

    /// WHAT RENDERS: Cycles — the path tracer, a plugin a copy may be without — or Cartoon — the
    /// viewport's own cartoon renderer, always there (the Cartoon tab's).
    enum class Engine { Cycles = 0, Cartoon = 1 };
    /// The tabs. On the window's tab column they stand: the three kinds of render, the Post
    /// Processing every picture wears, then the Monitor (which renders nothing). (The numbers are
    /// what PREF_RENDER_TAB stores, not the tabs' places: a tab is found by its page, pageOf.)
    enum class Tab { Cycles = 0, Enhance = 1, Cartoon = 2, Monitor = 3, Post = 4 };

    /// The process's Render window, created on first call (owned by @p owner), shown and raised
    /// (and brought back from the taskbar where it was minimized).
    static RenderWindow* open(QWidget* owner);
    /// Whether the process's Render window is OPEN — shown, minimized or not: false before it is
    /// first opened and while it is closed. (A window opened again starts blank: closeEvent.)
    static bool isOpen();
    /// The process's Render window if it has been made (shown or closed), else null.
    static RenderWindow* existing();

    /// Where the window's scene comes from (see Sources). Set before a render is started
    /// (MenuManager::openRenderWindow sets it at every opening).
    void setSources(Sources sources);
    /// THE CARTOON TAB'S CONTENT: the cartoon renderer's settings panel (properties/toonpanel.h),
    /// made by the shell with the viewport it controls and handed over once — the window takes it
    /// as its third tab, before the Monitor (owned from then on). A second call changes nothing.
    void setCartoonPanel(QWidget* panel);
    /// THE POST PROCESSING TAB'S CONTENT: the lens effects, bloom and film grain (properties/
    /// postpanel.h), made by the shell with the viewport and handed over once — the window takes
    /// it as the tab before the Monitor (owned from then on). A second call changes nothing.
    void setPostPanel(QWidget* panel);
    /// Brings @p tab to the front of the tab column (Render → Cartoon Settings…; the scripts' `ui
    /// pick render.tabs 0 <n>` does the same through the tab widget itself).
    void showTab(Tab tab);

    /// The engine the Render button renders with now: the Cartoon engine while the Cartoon tab is
    /// in front, Cycles otherwise (Render AI renders with Cycles first when no Cycles render of the
    /// scene as it is is shown).
    Engine renderEngine() const;
    /// Whether anything renders now: a Cycles render, the AI Enhance pass, a Render AI waiting
    /// for its Cycles render, or a Cartoon render waiting for its maps. The Render button is
    /// greyed meanwhile, and starts nothing.
    bool busy() const;

public slots:
    /// The Render button, and F12 in this window (Ctrl+Enter in a prompt box): what the tab in
    /// front makes, with the window's settings. Nothing while busy() or while what it would make
    /// is shown (the button is greyed), and nothing on the Performance tab; tells the user why when
    /// it cannot.
    void startRender();
    /// THE MAIN WINDOW'S RENDER: the Cycles tab brought to the front (the Cartoon tab in a copy
    /// without Cycles) and a render of the scene as it is now — whatever is shown. Nothing while
    /// busy().
    void renderScene();
    /// Render → Cartoon Settings… on a window that was closed: the Cartoon tab brought to the
    /// front and a Cartoon render of the scene as it is now. Nothing while busy().
    void renderCartoonScene();
    /// Esc: stops a running Cycles render (the picture so far is kept; a Render AI waiting for it
    /// is dropped), else a running AI Enhance pass (the picture shown stays as it was), else a
    /// Cartoon render waiting for its maps. False when nothing was running.
    bool stopRender();
    /// Save Image… (Ctrl+S): asks for a file — PNG, JPEG or OpenEXR, a name not yet taken in the
    /// folder used last offered — and saves what is shown.
    void saveImage();
    /// Ctrl+C: the picture shown, to the clipboard (a scripted run only says so).
    void copyImage();
    /// COMPARE held (@p held 1) or let go (0) — the footer's button, pressed and released, and the
    /// C key; the scripts' `ui call render.window 0 holdCompare <0|1>`. Nothing when the picture
    /// shown has nothing to compare with (the button is greyed).
    void holdCompare(int held);
    /// MAKE 4 (the AI Enhance tab's Variations): Render AI at four seeds in a row — the Seed box's
    /// and three picked at random (EnhanceStage::runVariations). Nothing while busy().
    void startVariations();
    /// THE RESULTS' STRIP under the picture: result @p index of the AI Enhance pass shown, and the
    /// tab's Strength and seed put to what it was made at (the scripts' `ui call render.window 0
    /// pickResult <n>`). Nothing for none such.
    void pickResult(int index);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    explicit RenderWindow(QWidget* owner);

    // ---- renderwindow.cpp: construction ----
    QWidget* buildFooter();    ///< under the tab column: Render, Compare, Save Image
    QWidget* buildStatusBar(); ///< the status text, the zoom, the engine's name, the progress bar
    void     connectParts();   ///< the footer's, the tabs', the view's and the session's signals
    void     restoreGeometryAndSplit(); ///< the window's place and the column's width, as last left
    void     storeGeometryAndSplit();
    void     showPictureMenu(const QPoint& at); ///< the picture's right-click menu
    /// THE MONITOR'S SAMPLER started or stopped by what the window is doing — reading while the
    /// window is shown or anything renders — and a render's beginning and end marked on its graphs.
    void     syncMonitor();
    QWidget* pageOf(Tab tab) const; ///< the tab's page (null for the Cartoon tab before it is handed over)

    // ---- renderwindow.cpp: the renders ----
    Tab   currentTab() const;
    QSize viewportSize() const; ///< the viewport's pixels (an empty size while it is not known)
    /// A Cycles render with the Cycles tab's settings. False when it could not start (the user is
    /// told why).
    bool startCyclesRender();
    /// RENDER AI: what the AI Enhance tab's boxes hold taken, the model downloaded first when it
    /// is not here, then the pass run on the Cycles render shown — or, when the picture shown is
    /// none (nothing yet, a Cartoon picture, a stopped render, a render of the scene as it was),
    /// a Cycles render made first and the pass run once it has finished (m_aiPending).
    /// @p variations above 1: Make 4's (startVariations).
    void startAiRender(int variations = 1);
    /// The AI Enhance pass run on the Cycles render shown, with the tab as it stands — at
    /// @p variations seeds when more than one. Each result is tagged with the key (enhanceKeyFor)
    /// it was asked at: the Render button reads the shown result's (renderShown).
    void runEnhancePass(int variations = 1);
    /// RENDER CARTOON: the maps a Cartoon render lacks put in the making and waited for
    /// (m_cartoonPending, cartoonMapsTick), then the picture drawn.
    void startCartoonRender();
    void cartoonMapsTick();
    /// The Cartoon picture itself: made at once by the viewport's renderer and shown.
    void drawCartoonRender();
    /// The session's render ended (finished, stopped or failed): the picture area's word, a
    /// waiting Render AI's pass, the taskbar's nudge.
    void renderEnded();
    /// A file name for Save Image: "render.<format used last>" in the folder used last, numbered
    /// so that it names no file that is there.
    QString suggestedSavePath() const;

    // WHAT IS SHOWN, AND WHAT A RENDER WOULD MAKE NOW: a key of each kind of render — the scene's
    // render stamp with the settings that kind is made with — compared with the key the picture
    // shown was made at. Equal: the Render button is greyed.
    QString cyclesKey() const;  ///< the scene and the Cycles tab's settings
    QString cartoonKey() const; ///< the scene with the cartoon settings, and the Size and transparency
    QString enhanceKey() const; ///< the AI Enhance tab's settings, the boxes as they stand
    QString enhanceKeyFor(qint64 seed) const; ///< … with @p seed in place of the Seed box's

    // ---- renderwindow_results.cpp: THE RESULTS' STRIP ----
    QWidget* buildResultStrip(); ///< under the picture: a button a result kept (hidden with fewer than two)
    void     refreshStrip();     ///< the strip follows the stage's results

    // ---- renderwindow_status.cpp: what the window says ----
    /// Whether what the Render button would make now is what is shown: the render finished, at
    /// the key it would be made at.
    bool renderShown() const;
    /// The Render button alone: its caption by the tab in front, whether it is live, its tooltip.
    void syncRenderButton();
    /// THE POST PROCESSING OF THE CYCLES RENDER SHOWN FOLLOWS THE SCENE'S: four times a second
    /// (with the stamp) the scene's post processing is compared with what the finished render
    /// shown was made with, and where they differ the render is made again from its kept picture
    /// (RenderSession::relook) — no new render. Not while anything runs, and NOT while the AI
    /// Enhance pass holds results: those were made of the picture as it is and are not thrown
    /// away by a slider; the Render button goes live instead (postPending), and pressing it —
    /// Render AI, or Render on the Cycles or the Post Processing tab — applies the settings
    /// (applyPostToRender), which lets the results go.
    void syncPostLook();
    /// Whether the finished Cycles render shown was made with other post processing than the
    /// scene's now (and could be given it).
    bool postPending() const;
    /// Gives the render shown the scene's post processing now. False where it could not.
    bool applyPostToRender();
    /// The scene's post processing as a key (part of the AI Enhance results' tags).
    QString postKey() const;
    /// The footer's other buttons and the engine's name, by what is shown.
    void syncControls();
    /// The status line, the progress bar and the window's title — then syncControls.
    void showStatus();
    QString renderStatus() const;  ///< the render's part of the status line
    QString enhanceStatus() const; ///< the AI Enhance pass's part ("" while it has nothing to say)
    void    showZoom();            ///< the zoom readout beside the status line
    /// The session's picture — or, Compare held, what it is compared with: a Cartoon render's
    /// comparison, the picture before its post processing — into the picture area (none: the
    /// area's hint shows).
    void refreshPicture();
    /// What Compare would show now: 0 nothing, 1 a Cartoon render's comparison, 2 the Cycles
    /// render before the AI Enhance pass, 3 (on the Post Processing tab, and only there) the
    /// picture before its post processing.
    int comparable() const;

    Sources       m_sources;
    RenderSession m_session;
    EnhanceStage* m_stage = nullptr; // the session's AI Enhance pass

    QString m_cyclesKeyOfRender;   // the Cycles render shown (or running) was made at this key ("": none)
    QString m_cartoonKeyOfPicture; // the Cartoon picture shown was made at this key
    QTimer* m_stampPoll = nullptr; // reads the scene's stamp while the window is shown
    QWidget* m_pictureProbe = nullptr; // a script's reading of the picture shown (refreshPicture)

    // The parts.
    QSplitter*       m_split = nullptr;        // the picture | the tab column
    RenderImageView* m_view = nullptr;
    QWidget*         m_strip = nullptr;        // the results' strip under the picture
    QVector<QToolButton*> m_stripButtons;      // … a button a result (EnhanceStage::kMostResults)
    QTabWidget*      m_tabs = nullptr;
    CyclesPanel*     m_cycles = nullptr;
    EnhancePanel*    m_enhance = nullptr;
    QWidget*         m_cartoonPanel = nullptr; // (setCartoonPanel)
    QWidget*         m_postPanel = nullptr;    // (setPostPanel)
    MonitorPanel*    m_monitor = nullptr;
    ResourceSampler* m_sampler = nullptr;      // the Monitor's readings (a thread of its own while it runs)
    QWidget*         m_footer = nullptr;       // Render, Compare, Save Image (hidden on the Performance tab)
    QPushButton*     m_render = nullptr;
    QPushButton*     m_compare = nullptr;
    QPushButton*     m_save = nullptr;
    QLabel*          m_statusText = nullptr;
    QLabel*          m_zoomText = nullptr;
    QLabel*          m_engineText = nullptr;
    QProgressBar*    m_progress = nullptr;

    // What is under way beside the session's own render.
    bool    m_aiPending = false;        // a Render AI waits for its Cycles render to finish
    int     m_aiVariations = 1;         // … at this many seeds (Make 4)
    bool    m_cartoonPending = false;   // a Render Cartoon waits for its maps
    int     m_cartoonMapsTotal = 0;     // … of which there were this many when it began to wait
    QTimer* m_cartoonMapsPoll = nullptr;
    QElapsedTimer m_cartoonClock;       // … since Render Cartoon was pressed (the time the status line says)
    bool    m_markedCycles = false;     // the Monitor's graphs have a Cycles render's start marked (its end is owed)
    bool    m_markedEnhance = false;    // … and the AI Enhance pass's
    bool    m_comparingCartoon = false; // Compare is held over a Cartoon render: its comparison is shown
    bool    m_comparingPost = false;    // Compare is held on the Post Processing tab: the picture before it is shown
    bool    m_compareKeyHeld = false;   // … by the C key

    bool    m_engineInstalled = false;  // an engine library is there (asked once: a folder listing)
    QString m_engineName;               // "Cycles 5.3.0", once the engine has been asked
    int     m_skippedSplats = 0;        // the Gaussian splat scenes the render's scene held
    bool    m_geometryRestored = false; // the stored place was applied (at the first show)
};

} // namespace pose

#endif // RENDERWINDOW_H
