// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderwindow.h
 * @brief The Render window (Render → Render Image, F12): a production render of the scene as
 *        the viewport shows it, appearing as it renders — by Cycles, the path tracer (a plugin),
 *        with its samples, device, denoising, the picture's size and transparency; enhanced by
 *        the AI Enhance pass; or drawn by the cartoon renderer, the viewport's own — and Save Image.
 *
 * THE LAYOUT IS THE MAIN WINDOW'S (2026-12-12): the picture on the left and, on the right, a
 * column of TABS on the window's own QTabWidget (West tabs, the global style sheet's), each a
 * properties tab built from the main window's builders (properties/propertyrows.h: the scroll
 * column, titled groups, scrub rows with their restore buttons, the picker fields, one label
 * column a tab) — so the window reads as the main window's side panel does:
 *   - CYCLES: Options (Samples, Device, Denoise), Image (Size, Transparent background — the
 *     Cartoon render's size and transparency too);
 *   - AI ENHANCE: Model (the list, the models folder's link, the download), Options (Strength,
 *     Backdrop, Close-ups), Prompt (the saved prompts, the boxes, Reset) — always live: the pass
 *     runs only when Render AI is pressed;
 *   - CARTOON: the cartoon renderer's settings — the ToonPanel, which was a tab of the main
 *     window's until this layout; the shell hands it over (setCartoonPanel), since it needs the
 *     viewport this window does not know.
 * A FOOTER under the tab column holds what acts on the picture — Render, Compare, Save Image —
 * and the status line runs under the picture and the column both. COMPARE, held, shows what the
 * picture is compared with: before the AI Enhance pass, the Cycles render as it was; for a
 * Cartoon render (2026-12-13), the same view as the viewport's PBR Shaded mode draws it, made
 * with the Cartoon render (VulkanRenderer::renderCartoon's comparison). THE RENDER BUTTON FOLLOWS THE
 * TAB IN FRONT: on the Cycles tab it makes a Cycles render ("Render"); on the AI Enhance tab it
 * runs the AI Enhance pass ("Render AI") on the Cycles render shown, rendering one first with the
 * Cycles tab's settings when the picture shown is none or not of the scene as it is; on the
 * Cartoon tab it makes a Cartoon render ("Render Cartoon"). (Until 2026-12-13 the Render tab had
 * an Engine picker, Cycles or Cartoon: the Cartoon tab is where a Cartoon render is made.) It is greyed while anything renders; Esc stops it.
 * AND IT IS GREYED ONCE WHAT IT WOULD MAKE IS SHOWN (2026-12-13): a render finished, of the scene
 * as it still is, with the settings it still has — until the scene changes (a pose, a material,
 * the lighting, the camera: the viewport's render stamp, VulkanWindow::renderStamp, read four
 * times a second), a setting does, or another tab, which makes another kind of picture, is in
 * front. The tab shown last is remembered.
 *
 * THE MAIN WINDOW'S RENDER (Render → Render Image, F12 there, the viewport strip's Render
 * button: renderScene) is always a fresh render of the scene as it is: the window opens on its
 * Cycles tab and renders — the AI Enhance pass and a Cartoon render are made from there, of what
 * is then shown (2026-12-13; until then the engine followed the viewport's shading mode and the
 * tab in front). A copy without the Cycles engine opens on the Cartoon tab and makes a Cartoon
 * render.
 *
 * One per process (RenderWindow::open), a window of its own owned by the main window, like the
 * User Manual: the viewport stays free, and posing goes on while a Cycles render runs — the render
 * is of the scene as it stood when Render was pressed (RenderSession holds that snapshot); a
 * Cartoon render is made on the spot and shown as a finished one. The window knows nothing of the
 * viewport: it is given functions — one that captures the scene for an engine, one that makes a
 * Cartoon picture, one that says the viewport's size (setSceneSource, setCartoonSource:
 * MenuManager::renderImage hands them the ViewportWidget's, every time it opens the window).
 */

#ifndef RENDERWINDOW_H
#define RENDERWINDOW_H

#include "rendersession.h"

#include <QPair>
#include <QPointer>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>

class QAction;
class QCheckBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QTabWidget;
class QTimer;
class QUrl;
class QToolButton;

namespace pose {

class DragNumberBox;
class EnhanceStage;
class MenuPickerButton;
class RenderImageView;
class RenderTabPage;

class RenderWindow : public QWidget {
    Q_OBJECT

public:
    using SceneSource = std::function<std::shared_ptr<RenderSceneHolder>()>;
    /// A Cartoon render of the scene at a size (ViewportWidget::renderCartoon), and the viewport's
    /// own size in pixels (the Size picker's "Viewport Size").
    using CartoonSource = std::function<bool(int width, int height, bool transparent, CartoonPicture& out, QString* error)>;
    using ViewportSizeSource = std::function<QSize()>;
    /// What a render of the scene would show, as a number that changes when anything it reads
    /// does (ViewportWidget::renderStamp); with @p cartoon, the cartoon renderer's settings too.
    using StampSource = std::function<std::uint64_t(bool cartoon)>;

    /// WHAT RENDERS: Cycles — the path tracer, a plugin a copy may be without — or Cartoon — the
    /// viewport's own cartoon renderer, always there (the Cartoon tab's).
    enum class Engine { Cycles = 0, Cartoon = 1 };
    /// The settings tabs, in their order on the window's tab column.
    enum class Tab { Cycles = 0, Enhance = 1, Cartoon = 2 };

    /// The process's Render window, created on first call (owned by @p owner), shown and raised.
    static RenderWindow* open(QWidget* owner);

    /// Where a render's scene comes from. Set before a render is started (MenuManager::renderImage
    /// sets it at every opening; setting the same source again changes nothing).
    void setSceneSource(SceneSource source) { m_source = std::move(source); }
    /// Where a Cartoon render comes from, and the viewport's size. Set with the scene's.
    void setCartoonSource(CartoonSource source, ViewportSizeSource viewportSize) {
        m_cartoonSource = std::move(source);
        m_viewportSize = std::move(viewportSize);
    }
    /// Where the scene's render stamp comes from (the Render button is greyed by it). Set with the
    /// scene's.
    void setStampSource(StampSource source);
    /// THE CARTOON TAB'S CONTENT: the cartoon renderer's settings panel (properties/toonpanel.h),
    /// made by the shell with the viewport it controls and handed over once — the window takes it
    /// as its third tab (owned from then on). A second call changes nothing.
    void setCartoonPanel(QWidget* panel);
    /// Brings @p tab to the front of the tab column (Render → Cartoon Settings…; the scripts' `ui
    /// pick render.tabs 0 <n>` does the same through the tab widget itself).
    void showTab(Tab tab);

    /// The engine the Render button renders with now: the Cartoon engine while the Cartoon tab is
    /// in front, Cycles otherwise (Render AI renders with Cycles first when no Cycles render of the
    /// scene as it is is shown).
    Engine renderEngine() const;
    /// Whether anything renders now: a Cycles render, the AI Enhance pass, or a Render AI waiting
    /// for its Cycles render. The Render button is greyed meanwhile, and starts nothing.
    bool busy() const;

    /// The page findLorasOnline opens — Civitai's LoRAs made for the model chosen in the Model
    /// list (civitailinks.h: the base models its family and names say it is made for), which are
    /// handed back in @p baseModels — or an empty URL where Civitai has no LoRAs for that kind of
    /// model AI Enhance can use.
    QUrl lorasPageForModel(QStringList* baseModels = nullptr) const;

public slots:
    /// The Render button, and F12 or Ctrl+Enter in this window: what the tab in front makes (see
    /// THE RENDER BUTTON FOLLOWS THE TAB IN FRONT), with the window's settings. Nothing while
    /// busy() or while what it would make is shown (the button is greyed); tells the user why
    /// when it cannot.
    void startRender();
    /// THE MAIN WINDOW'S RENDER: the Cycles tab brought to the front (the Cartoon tab in a copy
    /// without Cycles) and a render of the scene as it is now — whatever is shown. Nothing while
    /// busy().
    void renderScene();
    /// Esc: stops a running Cycles render (the picture so far is kept; a Render AI waiting for it
    /// is dropped), else a running AI Enhance pass (the picture shown stays as it was). False when
    /// nothing was running.
    bool stopRender();
    void saveImage();
    /// COMPARE held (@p held 1) or let go (0) — the footer's button, pressed and released; the
    /// scripts' `ui call render.window 0 holdCompare <0|1>`. Over a Cartoon render, the same view
    /// as the viewport's PBR Shaded mode draws it (RenderSession::comparisonImage); over a Cycles
    /// render the AI Enhance pass was run on, that render as it was before the pass. Nothing when
    /// the picture shown has nothing to compare with (the button is greyed).
    void holdCompare(int held);

    // THE PROMPT (the AI Enhance tab's Prompt group): the prompt the AI Enhance pass runs with, in a
    // box of its own — the chosen model's own until it is changed — with the prompts the user has
    // saved. Render AI runs the pass with what the box holds; typing in it runs nothing.
    /// The chosen model's own prompt back in the box (the Reset button; the picker's "Default").
    void resetPrompt();
    /// Saves the box's prompt under @p name, a saved one of that name replaced — the work half of
    /// "Save Prompt As…", which asks for the name. An empty name or an empty prompt is refused.
    void savePromptAs(const QString& name);
    /// Deletes the saved prompt @p name — the work half of "Delete Saved Prompt…".
    void deletePrompt(const QString& name);
    /// Opens the AI models folder in the file manager (the Model picker's "Open Folder"). Made
    /// first if it is not there. A scripted run only says which folder it would open.
    void openModelsFolder();
    /// Opens Civitai's model list in the web browser, filtered to the models AI Enhance can run
    /// (civitai::modelsPage) — the Model group's "Find Models on Civitai". A scripted run only
    /// says which page it would open.
    void findModelsOnline();
    /// Opens Civitai's LoRAs for the model chosen in the web browser (lorasPageForModel) — the
    /// LoRAs group's "Find LoRAs on Civitai". A scripted run only says which page it would open.
    void findLorasOnline();

    // THE LORAS (the AI Enhance tab's LoRAs group, 2026-12-13): kLoraSlots slots, each a LoRA of
    // the LoRAs folder — "None" until one is chosen — and its weight in percent. A LoRA made for
    // another model than the chosen one is greyed in the list and left out of a run
    // (EnhanceService::lorasFor). Render AI runs the pass with them; choosing runs nothing.
    /// The LoRA @p key (its file's path; "" = none) into slot @p slot at its own weight — what a
    /// pick in the slot's list does (a saved prompt's LoRAs, a script).
    void setLora(int slot, const QString& key);
    /// Opens the LoRAs folder in the file manager (the LoRAs group's "Open LoRAs Folder"). Made
    /// first if it is not there. A scripted run only says which folder it would open.
    void openLorasFolder();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    explicit RenderWindow(QWidget* owner);
    // The constructor's parts (each builds its widgets as children of the window).
    QWidget* buildFooter();     ///< Under the tab column: Render, Compare, Save Image.
    QWidget* buildCyclesTab();  ///< The Cycles tab: Options (Samples, Device, Denoise); Image (Size, Transparent).
    QWidget* buildEnhanceTab(); ///< The AI Enhance tab: Model, Options, Prompt.
    QWidget* buildStatusBar();  ///< The status text, the engine's name, the progress bar.
    /// A picker row of @p page's form @p form: the label (into the page's label column) and the
    /// field with the properties tabs' picker look. Returns the label (greyed with the row).
    QLabel* addPickerRow(RenderTabPage* page, QFormLayout* form, const QString& label, MenuPickerButton* picker);
    void     connectControls(); ///< The controls' and the session's signals (after loadSettings).

    /// THE ENGINE IS ASKED LATE. The Device picker's list is the engine's, and the first question
    /// asked of the engine LOADS it (its library and what that brings, then the devices' drivers):
    /// ensureDevices does that once — when the Cycles tab is, or comes, in front, or a Cycles
    /// render is started; never for a window opened on its Cartoon tab to make a Cartoon render,
    /// which needs no engine. buildDevices is its work.
    void ensureDevices();
    void buildDevices();
    void loadSettings();
    void storeSettings();
    void syncControls();
    /// The Render button alone: its caption by the tab in front, and whether it is live (see AND IT
    /// IS GREYED ONCE WHAT IT WOULD MAKE IS SHOWN). syncControls's first part; also run on every
    /// setting's change and by the stamp's poll.
    void syncRenderButton();
    void showStatus();
    /// The session's picture, as it stands, into the picture area (none: the area's hint shows).
    void refreshPicture();
    /// The size a render is made at: the chosen preset, or the viewport's own (@p view).
    QSize renderSize(const RenderSceneHolder::View& view) const;

    /// A Cartoon render: made at once by the viewport's renderer and shown.
    void startCartoonRender();
    /// A Cycles render with the Cycles tab's settings. False when it could not start (the user is
    /// told why).
    bool startCyclesRender();
    /// RENDER AI: the box's prompt taken, the model downloaded first when it is not here (the
    /// first-use download), then the pass run on the Cycles render shown — or, when the picture
    /// shown is none (nothing yet, a Cartoon picture, a stopped render), a Cycles render made
    /// first and the pass run once it has finished (m_aiPending).
    void startAiRender();
    /// The AI Enhance pass run on the Cycles render shown, with the boxes' prompts as they stand
    /// (recorded: enhanceKey).
    void runEnhancePass();

    // WHAT IS SHOWN, AND WHAT A RENDER WOULD MAKE NOW: a key of each kind of render — the scene's
    // render stamp with the settings that kind is made with — compared with the key the picture
    // shown was made at. Equal: the Render button is greyed.
    QString cyclesKey() const;   ///< the scene and the Cycles tab's Size, Transparent, Samples, Device, Denoise
    QString cartoonKey() const;  ///< the scene with the cartoon settings, Size and Transparent
    QString enhanceKey() const;  ///< the AI Enhance tab's settings and the prompt boxes as they stand
    /// Whether what the Render button would make now is what is shown: the render finished, at
    /// the key it would be made at.
    bool renderShown() const;

    // THE AI ENHANCE PASS (the session's EnhanceStage): the settings in the controls handed to it
    // (nothing runs: Render AI runs the pass), the Model picker filled from the service's models,
    // the first-use download (true: the model is here now), and the pass's line in the status bar.
    void applyEnhanceSettings();
    void fillEnhanceModels();
    bool offerEnhanceDownload();
    /// The standard model a download would make the pass runnable with ("" = none is wanted): the
    /// stage's word after a run, or — before any — the chosen model's own state.
    QString wantedEnhanceDownload() const;
    QString enhanceStatus() const;
    /// THE SEED (2026-12-14): the number the box holds as it stands — a whole number, cut to
    /// 0..kMostEnhanceSeed — or the seed last taken when the box holds none (it is empty, or being
    /// typed into with nothing yet). takeSeedText takes it: the box rewritten as the number it
    /// holds, the setting stored and handed to the pass (nothing runs). setSeed puts a seed in.
    qint64 seedInBox() const;
    void   takeSeedText();
    void   setSeed(qint64 seed);

    // The prompt's parts (see THE PROMPT above).
    /// The chosen model's own prompt ("" while no model is known).
    QString defaultPrompt() const;
    /// The own prompt of the model @p modelKey names ("" without a helper or a model).
    QString defaultPromptOf(const QString& modelKey) const;
    /// The chosen model's own negative prompt ("" for none, or while no model is known).
    QString defaultNegative() const;
    /// Whether a negative prompt has an effect on the chosen model (a run with guidance).
    bool negativeTakesEffect() const;
    /// Whether the chosen model makes close-ups of hands and feet.
    bool modelMakesCloseups() const;
    /// Puts @p text in the negative box without it counting as an edit.
    void setNegativeText(const QString& text);
    /// Whether both boxes hold the model's own (an emptied prompt box is the model's own).
    bool promptsAtDefault() const;
    /// The box's prompt as a setting: "" when it is the model's own (white space at its ends aside).
    QString boxPromptSetting() const;
    /// The box's prompt taken as the setting the pass runs with, and stored (Render AI, a pick, Reset;
    /// closing the window): a prompt equal to the model's own is stored as none, an emptied box
    /// gets the model's own back. Runs nothing.
    void takeBoxPrompt();
    /// Puts @p text in the box without it counting as an edit.
    void setPromptText(const QString& text);
    /// The box showing the model's own prompt follows the model: when the prompt is the model's
    /// and the box has not been edited, the (new) model's own is put in it.
    void followDefaultPrompt();
    /// The picker's entries (Default, the saved prompts) and its caption, Reset's state, by the
    /// box as it stands.
    void fillPromptPicker();
    void syncPromptControls();
    void loadSavedPrompts();
    void storeSavedPrompts();
    void askSavePrompt();
    void askDeletePrompt();
    /// The saved prompt the box holds exactly (-1: none).
    int savedPromptInBox() const;

    // The LoRAs' parts (see THE LORAS above).
    /// The LoRAs group's rows (the AI Enhance tab's constructor part).
    void buildLoraRows(RenderTabPage* page, QFormLayout* form);
    /// Each slot's list: None, the LoRAs of the models folder — greyed where one is for another
    /// model — and what is still being read; the slot's choice as its caption.
    void fillLoraPickers();
    /// The slots' rows live or greyed, their tooltips and their trigger-word actions.
    void syncLoraControls();
    /// The slots as settings: each a key ("" = none) and a weight in percent.
    QVector<QPair<QString, int>> loraSettings() const;
    /// The slots as one piece of text, for enhanceKey.
    QString loraKeyText() const;
    /// The slots set from @p settings (a saved prompt's LoRAs, the stored ones), the list refilled.
    void applyLoraSettings(const QVector<QPair<QString, int>>& settings);

    SceneSource        m_source;
    StampSource        m_stamp;
    QString            m_cyclesKeyOfRender;   // the Cycles render shown (or running) was made at this key ("": none)
    QString            m_cartoonKeyOfPicture; // the Cartoon picture shown was made at this key
    QString            m_enhanceKeyOfRun;     // the AI Enhance pass last asked for was run at this key
    QTimer*            m_stampPoll = nullptr; // reads the scene's stamp while the window is shown
    CartoonSource      m_cartoonSource;
    ViewportSizeSource m_viewportSize;
    RenderSession      m_session;

    QPushButton*      m_render = nullptr;
    QPushButton*      m_save = nullptr;
    QTabWidget*       m_tabs = nullptr;        // the settings tabs, right of the picture
    QWidget*          m_cartoonPanel = nullptr; // the Cartoon tab's content (setCartoonPanel)
    MenuPickerButton* m_size = nullptr;
    MenuPickerButton* m_device = nullptr;
    QLabel*           m_deviceLabel = nullptr;
    DragNumberBox*    m_samples = nullptr;
    QLabel*           m_samplesLabel = nullptr;
    QWidget*          m_samplesRestore = nullptr;
    QCheckBox*        m_denoise = nullptr;
    QCheckBox*        m_transparent = nullptr;
    RenderImageView*  m_view = nullptr;
    QLabel*           m_statusText = nullptr;
    QLabel*           m_engineText = nullptr;
    QProgressBar*     m_progress = nullptr;
    DragNumberBox*    m_strength = nullptr;
    QLabel*           m_strengthCaption = nullptr;
    QWidget*          m_strengthRestore = nullptr;
    QLabel*           m_modelCaption = nullptr;
    MenuPickerButton* m_model = nullptr;
    QCheckBox*        m_enhanceBackdrop = nullptr; // over an image backdrop: ticked, enhanced too; else kept as rendered
    QPushButton*      m_compare = nullptr;
    bool              m_comparingCartoon = false;  // Compare is held over a Cartoon render: its comparison is shown
    QPushButton*      m_getModel = nullptr;
    QWidget*          m_getModelRow = nullptr;        // Download Model…'s row, shown while the model is missing
    QFormLayout*      m_modelForm = nullptr;          // the Model group's rows
    QPushButton*      m_openModels = nullptr;         // "Open Models Folder": the AI models folder
    QPushButton*      m_findModels = nullptr;         // "Find Models on Civitai": a web page of models the pass runs
    QPushButton*      m_openLoras = nullptr;          // "Open LoRAs Folder": the LoRAs folder
    QPushButton*      m_findLoras = nullptr;          // "Find LoRAs on Civitai": the chosen model's LoRAs on the web
    QLabel*           m_promptCaption = nullptr;
    MenuPickerButton* m_promptPicker = nullptr;        // Default, the saved prompts
    QPlainTextEdit*   m_prompt = nullptr;              // the prompt, as it stands
    QPushButton*      m_resetPrompt = nullptr;
    QAction*          m_savePromptAction = nullptr;    // the picker's "Save Prompt As…"
    QAction*          m_deletePromptAction = nullptr;  // … and "Delete Saved Prompt…"
    QString           m_promptSetting;                 // the prompt the pass runs with ("" = the model's own)
    QString           m_promptDefaultShown;            // the model's own prompt as last put in the box
    bool              m_settingPrompt = false;         // the box is being filled by code
    QLabel*           m_negativeCaption = nullptr;
    QPlainTextEdit*   m_negative = nullptr;            // the negative prompt, as it stands
    QString           m_negativeSetting;               // the negative prompt the pass runs with, when not the model's own
    bool              m_negativeOwn = true;            // … which it is
    QString           m_negativeDefaultShown;          // the model's own negative as last put in the box
    QCheckBox*        m_closeups = nullptr;            // close-ups of hands and feet
    QLabel*           m_seedCaption = nullptr;
    QLineEdit*        m_seed = nullptr;                // the seed, as typed
    QPushButton*      m_seedRandom = nullptr;          // "Random": a new seed
    QToolButton*      m_seedRestore = nullptr;         // back to 42
    qint64            m_seedSetting = 42;              // the seed last taken (the pass runs with it)
    struct SavedPrompt {
        QString name;
        QString prompt;
        QString negative;
        bool    hasNegative = false; ///< (a prompt saved before there was a negative box has none: it leaves the box as it is)
        QVector<QPair<QString, int>> loras; ///< the LoRAs it was saved with
        bool    hasLoras = false;    ///< (a prompt saved before there were LoRAs leaves the slots as they are)
    };
    static constexpr int kLoraSlots = 2;
    struct LoraSlot {
        QLabel*           caption = nullptr;
        MenuPickerButton* picker = nullptr;
        QLabel*           weightCaption = nullptr;
        DragNumberBox*    weight = nullptr;
        QToolButton*      weightRestore = nullptr;
        QStringList       keys;                      // the list's entries' keys ("" = None, or a line that says something)
        QString           key;                       // the LoRA chosen ("" = none)
        bool              weightEditing = false;     // a scrub or a type-in of the weight is open
    };
    std::array<LoraSlot, kLoraSlots> m_loraSlots;
    QVector<SavedPrompt> m_savedPrompts;               // by name
    QString              m_pickedPrompt;               // the saved prompt picked or saved last (savedPromptInBox)
    EnhanceStage*     m_stage = nullptr;           // the session's pass
    QStringList       m_modelKeys;                 // the Model picker's items' keys
    QString           m_modelKey;                  // the model chosen ("" = the service's pick)
    bool              m_strengthEditing = false;   // a scrub or a type-in of the Strength is open
    bool              m_offeringDownload = false;  // the first-use dialog is up
    bool              m_aiPending = false;         // a Render AI waits for its Cycles render to finish
    bool              m_enhanceListening = false;  // connected to the service's model list

    QVector<RenderDevice> m_devices;              // the engine's devices, once it has been asked (ensureDevices)
    bool                  m_devicesBuilt = false; // … which it has
    bool                  m_engineInstalled = false; // an engine library is there (asked once: a folder listing)
    QString               m_engineError;          // why an INSTALLED engine offered no device: it would not load
    int                   m_skippedSplats = 0;
};

} // namespace pose

#endif // RENDERWINDOW_H
