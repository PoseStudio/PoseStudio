// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancepanel.h
 * @brief The Render window's AI ENHANCE tab: everything the AI Enhance pass is run WITH — the
 *        model, up to two LoRAs, the Strength, the seed, the backdrop and close-up choices, and
 *        the prompt with the prompts the user has saved.
 *
 * NOTHING HERE RUNS THE PASS. The tab is always live (greyed only in a copy without the AI
 * Enhance helper): every control is a setting, handed to the session's EnhanceStage as it is
 * changed (EnhanceStage::setSettings, which runs nothing) and stored (PREF_RENDER_ENHANCE_*).
 * The pass runs when the window's Render AI button is pressed — or Ctrl+Enter in a prompt box,
 * which this tab passes on (renderRequested). The window asks the tab for the KEY of what it
 * holds (settingsKey: Render AI is greyed while the pass's picture shown was made with exactly
 * that) and has it take what is still being typed (takeBoxes) before a run.
 *
 * THE GROUPS, top to bottom:
 *   - MODEL: the list — PoseStudio's standard model and the user's own model files in the AI
 *     models folder (enhance/enhancemodelstore.h), looked through again each time it is opened,
 *     ending with greyed lines for what else the folder holds — the folder's link, Civitai's
 *     list of models the pass can run, and Download Model… while the chosen one is missing.
 *   - LORAS: kLoraSlots slots, each a LoRA of the loras folder ("None" until one is chosen) and
 *     its weight in percent. A LoRA made for another model than the chosen one is greyed in the
 *     list and left out of a run (EnhanceService::lorasFor).
 *   - OPTIONS: Strength; the SEED (a box, Random, the arrow back to 42); Enhance backdrop (over a
 *     backdrop picture: ticked, enhanced too; unticked, kept as rendered); Close-ups of hands
 *     and feet.
 *   - PROMPT: the saved prompts' list (Model's Own first), the prompt box, the negative prompt
 *     box, Reset. THE PROMPT IS THE MODEL'S OWN until it is changed — each model has its own
 *     (an editing model is given an instruction, a model of the user's own a description) — and
 *     boxes that show the model's own follow the model when another is chosen; a prompt of the
 *     user's own stays. A saved prompt remembers its negative prompt and its LoRAs.
 *
 * ONE CLASS, FOUR TRANSLATION UNITS (the Materials tab's pattern):
 *   enhancepanel.cpp          construction, the settings (load, store, hand to the stage), the seed
 *   enhancepanel_models.cpp   the Model group: the list, the download, the folder and web links
 *   enhancepanel_prompts.cpp  the Prompt group: the boxes, the model's own, the saved prompts
 *   enhancepanel_loras.cpp    the LoRAs group: the slots, their lists and weights
 */

#ifndef ENHANCEPANEL_H
#define ENHANCEPANEL_H

#include "enhancememory.h"
#include "rendertabpage.h"

#include <QPair>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVector>

#include <array>

class QAction;
class QCheckBox;
class QFormLayout;
class QJsonArray;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QToolButton;

namespace pose {

class DragNumberBox;
class EnhanceService;
class EnhanceStage;
class MenuPickerButton;
struct EnhanceModelChoice;
struct EnhanceRefusedFile;

class EnhancePanel : public RenderTabPage {
    Q_OBJECT

public:
    static constexpr int kLoraSlots = 2;
    /// What the Strength row's restore button goes back to.
    static constexpr int kDefaultStrength = 50;

    /// @p stage: the pass these settings are for (the session's; it outlives the panel).
    EnhancePanel(EnhanceStage* stage, QWidget* parent);

    /// Whether this copy has the AI Enhance helper beside it. Asked ONCE a process: the answer is
    /// two lookups in the file system, and the Render window's status line asks at every update.
    static bool helperPresent();

    /// Everything the tab holds that a run is made with — the boxes AS THEY STAND, typed or not —
    /// as one piece of text: two runs at the same key make the same picture.
    QString settingsKey() const;
    /// … the same with the seed @p seed in place of the box's (a variation's: VARIATIONS).
    QString settingsKeyWithSeed(qint64 seed) const;
    /// THE RESULTS (enhancestage.h): the Strength and the seed a result shown was made at, put in
    /// the tab — what picking a result of the Render window's strip does. Runs nothing.
    void showResultSettings(int strength, qint64 seed);
    /// What is still being typed is taken as the setting the pass runs with, and stored: the seed
    /// box (rewritten as the number it holds) and the prompt boxes (a prompt equal to the model's
    /// own is stored as none; an emptied box gets the model's own back). Runs nothing. Before a
    /// run, and when the window closes.
    void takeBoxes();

    /// The standard model a download would make the pass runnable with ("" = none is wanted): the
    /// CHOSEN model as it stands, standard and not yet downloaded.
    QString wantedDownload() const;
    /// THE FIRST-USE DOWNLOAD: offers wantedDownload()'s model (a dialog: what, how big, the
    /// licenses, from where). True when the model is here now.
    bool offerDownload();

    /// THE CARD (enhancememory.h): how a pass of the chosen model fits the chosen device, by the
    /// devices the helper listed last (Unknown before any).
    EnhanceMemoryPlan memoryPlan() const;
    /// Before Render AI: where the chosen model does not fit the chosen device even fitted to it,
    /// asks — the processor (very slow), Render AI anyway, or nothing. True to go on. A scripted
    /// run only says so in its log, and goes on.
    bool confirmMemory();

    /// The own prompt of the model @p modelKey names ("" without a helper or a model) — a result's
    /// prompt other than its model's own is "your prompt" in the status line.
    QString defaultPromptOf(const QString& modelKey) const;

    /// The page findLorasOnline opens — Civitai's LoRAs made for the model chosen in the Model
    /// list (enhance/civitailinks.h: the base models its family and names say it is made for),
    /// which are handed back in @p baseModels — or an empty URL where Civitai has no LoRAs for
    /// that kind of model AI Enhance can use.
    QUrl lorasPageForModel(QStringList* baseModels = nullptr) const;

public slots:
    // ---- the prompt (enhancepanel_prompts.cpp) ----
    /// The chosen model's own prompt and negative prompt back in the boxes (the Reset button; the
    /// saved list's "Model's Own").
    void resetPrompt();
    /// Saves the boxes' prompt, negative prompt and the LoRA slots under @p name, a saved one of
    /// that name replaced — the work half of "Save Prompt As…", which asks for the name. An
    /// empty name or an empty prompt is refused.
    void savePromptAs(const QString& name);
    /// Deletes the saved prompt @p name — the work half of "Delete Saved Prompt…".
    void deletePrompt(const QString& name);

    // ---- the model (enhancepanel_models.cpp) ----
    /// Opens the AI models folder in the file manager, made first if it is not there. A scripted
    /// run only says which folder it would open (every link of the tab does the same).
    void openModelsFolder();
    /// Opens Civitai's model list in the web browser, filtered to the models AI Enhance can run
    /// (civitai::modelsPage).
    void findModelsOnline();

    // ---- the device (enhancepanel_device.cpp) ----
    /// The pass runs on the device @p name ("" = automatic; a name the helper lists: "Vulkan0",
    /// "CPU") — what a pick in the Device list does.
    void setDevice(const QString& name);

    // ---- the LoRAs (enhancepanel_loras.cpp) ----
    /// The LoRA @p key (its file's path; "" = none) into slot @p slot at its own weight — what a
    /// pick in the slot's list does.
    void setLora(int slot, const QString& key);
    /// Opens the models folder's loras folder in the file manager, made first if it is not there.
    void openLorasFolder();
    /// Opens Civitai's LoRAs for the model chosen in the web browser (lorasPageForModel).
    void findLorasOnline();

signals:
    /// A setting changed — also one still being typed (the seed's box, a prompt box) — or what
    /// the tab can run did (a model downloaded, the list read again): what Render AI would make
    /// is no longer what it was.
    void settingsChanged();
    /// Ctrl+Enter in a prompt box: Render AI.
    void renderRequested();
    /// Make 4 (VARIATIONS): Render AI at four seeds — the seed's and three picked at random.
    void variationsRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    /// The LoRAs of a slot or of a saved prompt: each a key ("" = none) and a weight in percent.
    using LoraSettings = QVector<QPair<QString, int>>;

    // ---- enhancepanel.cpp: construction and the settings ----
    void buildModelGroup(QFormLayout* form);   ///< the list, the two links, Download Model…
    void buildOptionsGroup(QFormLayout* form); ///< Strength, Seed, Enhance backdrop, Close-ups
    void buildPromptGroup(QFormLayout* form);  ///< the saved list, the two boxes, Reset
    void connectControls();                    ///< the controls' signals (after load: loading stores nothing)
    void listenToService();                    ///< the service's model list, once it is there
    void load();                               ///< the stored settings into the controls and members
    void store();                              ///< … and back (renderprefs: only what changed is written)
    /// The settings as the tab stands handed to the stage (nothing runs), and settingsChanged().
    void applySettings();
    /// What follows the chosen model and the service's list: Download Model…'s row, the Civitai
    /// LoRA link, the close-ups' and the negative box's states with their tooltips, the prompt
    /// and LoRA rows.
    void syncControls();
    /// THE SEED: the number the box holds as it stands — a whole number, cut to
    /// 0..kMostEnhanceSeed — or the seed last taken when the box holds none. takeSeedText takes
    /// it (the box rewritten as the number it holds); setSeed puts a seed in.
    qint64 seedInBox() const;
    void   takeSeedText();
    void   setSeed(qint64 seed);

    // ---- enhancepanel_models.cpp: the model ----
    /// The process's AI Enhance service, made if it is not there (null in a copy without the
    /// helper); and only if it has been made already.
    static EnhanceService* enhanceService();
    static EnhanceService* existingEnhanceService();
    /// The model @p key names as the service picks it ("" = its own pick); null while none is known.
    const EnhanceModelChoice* modelChoice(const QString& key) const;
    /// The model chosen in the list.
    const EnhanceModelChoice* chosenModel() const { return modelChoice(m_modelKey); }
    /// The Model list filled from the service's models, with its greyed lines.
    void fillModels();

    // ---- enhancepanel_device.cpp: the Device row ----
    /// The Device list from the devices the helper listed: Automatic, each graphics card, the
    /// processor — each with its memory, and the chosen model's fit said where it is short.
    void fillDevices();
    /// The Device row's tooltip: where the pass runs, and how the chosen model fits there.
    void syncDeviceTip();
    /// Connected to the service's devices (once), and a helper started to list them if none has.
    void listenToDevices();
    /// Whether a negative prompt has an effect on the chosen model (a run with guidance).
    bool negativeTakesEffect() const;
    /// Whether the chosen model makes close-ups of hands and feet.
    bool modelMakesCloseups() const;
    /// Whether the chosen model makes a close-up of the face.
    bool modelMakesFaceCloseup() const;

    // ---- enhancepanel_prompts.cpp: the prompt ----
    QString defaultPrompt() const;   ///< the chosen model's own prompt ("" while no model is known)
    QString defaultNegative() const; ///< … and its own negative prompt ("" for none)
    void    setPromptText(const QString& text);   ///< into the box, without it counting as an edit
    void    setNegativeText(const QString& text); ///< likewise
    /// Whether both boxes hold the model's own (an emptied prompt box is the model's own).
    bool promptsAtDefault() const;
    /// The box's prompt as a setting: "" when it is the model's own (white space at its ends aside).
    QString boxPromptSetting() const;
    /// The boxes' prompts taken as the settings the pass runs with, and stored.
    void takeBoxPrompt();
    /// Boxes showing the model's own prompts follow the model: the (new) model's own is put in them.
    void followDefaultPrompt();
    /// The saved list's entries (Model's Own, the saved prompts).
    void fillPromptPicker();
    /// The saved list's caption, Reset and the two actions, by the boxes as they stand.
    void syncPromptControls();
    void loadSavedPrompts();
    void storeSavedPrompts();
    void askSavePrompt();   ///< "Save Prompt As…": asks for the name
    void askDeletePrompt(); ///< "Delete Saved Prompt…": asks whether
    /// The saved prompt the boxes hold exactly (-1: none).
    int savedPromptInBox() const;

    // ---- enhancepanel_loras.cpp: the LoRAs ----
    void buildLoraGroup(QFormLayout* form); ///< the slots' rows and the two links
    void connectLoraControls();
    /// Each slot's list: None, the LoRAs of the loras folder — greyed where one is for another
    /// model — and what is still being read; the slot's choice as its caption.
    void fillLoraPickers();
    /// The slots' rows live or greyed, their tooltips.
    void syncLoraControls();
    LoraSettings loraSettings() const;                    ///< the slots as settings
    QString      loraKeyText() const;                     ///< … as one piece of text, for settingsKey
    void         applyLoraSettings(const LoraSettings&);  ///< the slots set (a saved prompt's, the stored ones)
    static LoraSettings lorasFromJson(const QJsonArray& array); ///< [{path, weight}], as stored
    static QJsonArray   lorasToJson(const LoraSettings& loras);
    /// The models folder's loras folder (the service's, else the default models folder's).
    static QString lorasFolder();

    /// A saved prompt.
    struct SavedPrompt {
        QString      name;
        QString      prompt;
        QString      negative;
        bool         hasNegative = false; ///< (one saved before there was a negative box has none: it leaves the box as it is)
        LoraSettings loras;               ///< the LoRAs it was saved with
        bool         hasLoras = false;    ///< (one saved before there were LoRAs leaves the slots as they are)
    };
    /// One LoRA slot's rows and state.
    struct LoraSlot {
        QLabel*           caption = nullptr;
        MenuPickerButton* picker = nullptr;
        QLabel*           weightCaption = nullptr;
        DragNumberBox*    weight = nullptr;
        QToolButton*      weightRestore = nullptr;
        QStringList       keys;                  // the list's entries' keys ("" = None, or a line that says something)
        QString           key;                   // the LoRA chosen ("" = none)
        bool              weightEditing = false; // a scrub or a type-in of the weight is open
    };

    EnhanceStage* m_stage = nullptr; // the session's pass

    // The Model group.
    MenuPickerButton* m_model = nullptr;
    QLabel*           m_modelCaption = nullptr;
    QFormLayout*      m_modelForm = nullptr;
    QPushButton*      m_openModels = nullptr;   // "Open Models Folder"
    QPushButton*      m_findModels = nullptr;   // "Find Models on Civitai"
    QPushButton*      m_getModel = nullptr;     // "Download Model…"
    QWidget*          m_getModelRow = nullptr;  // … its row, shown while the chosen model is missing
    QStringList       m_modelKeys;              // the list's items' keys
    QString           m_modelKey;               // the model chosen ("" = the service's pick)
    bool              m_offeringDownload = false; // the first-use dialog is up
    bool              m_listening = false;      // connected to the service's model list

    // The Device row (enhancepanel_device.cpp).
    MenuPickerButton* m_device = nullptr;
    QLabel*           m_deviceCaption = nullptr;
    QStringList       m_deviceNames;            // the list's items' device names ("" = automatic)
    QString           m_deviceSetting;          // the device chosen ("" = automatic)
    bool              m_listeningDevices = false; // connected to the service's devices

    // The LoRAs group.
    std::array<LoraSlot, kLoraSlots> m_loraSlots;
    QPushButton*      m_openLoras = nullptr;    // "Open LoRAs Folder"
    QPushButton*      m_findLoras = nullptr;    // "Find LoRAs on Civitai"

    // The Options group.
    DragNumberBox*    m_strength = nullptr;
    QLabel*           m_strengthCaption = nullptr;
    QWidget*          m_strengthRestore = nullptr;
    bool              m_strengthEditing = false; // a scrub or a type-in of the Strength is open
    QLabel*           m_seedCaption = nullptr;
    QLineEdit*        m_seed = nullptr;         // the seed, as typed
    QPushButton*      m_seedRandom = nullptr;
    QToolButton*      m_seedRestore = nullptr;
    QLabel*           m_variationsCaption = nullptr;
    QPushButton*      m_variations = nullptr;   // Make 4
    qint64            m_seedSetting = 42;       // the seed last taken (the pass runs with it)
    QCheckBox*        m_enhanceBackdrop = nullptr; // over a backdrop picture: ticked, enhanced too
    QCheckBox*        m_closeups = nullptr;
    QCheckBox*        m_faceCloseup = nullptr;    ///< THE FACE'S CLOSE-UP (enhancestage.h; on by default)
    QCheckBox*        m_fullResolution = nullptr; ///< FULL RESOLUTION (enhancestage.h)
    QCheckBox*        m_keepLoaded = nullptr;   ///< the model kept on the card through a render

    // The Prompt group.
    QLabel*           m_promptCaption = nullptr;
    MenuPickerButton* m_promptPicker = nullptr;     // Model's Own, the saved prompts
    QPlainTextEdit*   m_prompt = nullptr;           // the prompt, as it stands
    QLabel*           m_negativeCaption = nullptr;
    QPlainTextEdit*   m_negative = nullptr;         // the negative prompt, as it stands
    QPushButton*      m_resetPrompt = nullptr;
    QAction*          m_savePromptAction = nullptr;   // the saved list's "Save Prompt As…"
    QAction*          m_deletePromptAction = nullptr; // … and "Delete Saved Prompt…"
    QString           m_promptSetting;          // the prompt the pass runs with ("" = the model's own)
    QString           m_promptDefaultShown;     // the model's own prompt as last put in the box
    QString           m_negativeSetting;        // the negative prompt the pass runs with, when not the model's own
    bool              m_negativeOwn = true;     // … which it is
    QString           m_negativeDefaultShown;   // the model's own negative as last put in the box
    bool              m_settingPrompt = false;  // a box is being filled by code
    QVector<SavedPrompt> m_savedPrompts;        // by name
    QString           m_pickedPrompt;           // the saved prompt picked or saved last (savedPromptInBox)
};

} // namespace pose

#endif // ENHANCEPANEL_H
