// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancepanel.cpp
 * @brief The Render window's AI Enhance tab: its construction, and its settings — loaded, stored,
 *        handed to the pass. See enhancepanel.h (the class is four translation units).
 */

#include "enhancepanel.h"

#include "constants.h"
#include "dragnumberbox.h"
#include "enhanceservice.h"
#include "enhancestage.h"
#include "menupickerbutton.h"
#include "renderprefs.h"

#include <QAction>
#include <QCheckBox>
#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpressionValidator>
#include <QStringList>
#include <QTimer>
#include <QToolButton>

#include <algorithm>

namespace pose {

bool EnhancePanel::helperPresent() {
    static const bool present = EnhanceService::helperPresent();
    return present;
}

EnhancePanel::EnhancePanel(EnhanceStage* stage, QWidget* parent)
    : RenderTabPage(QStringLiteral("RenderEnhancePanel"), parent), m_stage(stage) {
    setProperty("testId", QStringLiteral("render.enhance.panel")); // (a script's `ui call`: savePromptAs, deletePrompt)
    buildModelGroup(group(tr("Model")));
    buildLoraGroup(group(tr("LoRAs")));
    buildOptionsGroup(group(tr("Options")));
    buildPromptGroup(group(tr("Prompt")));
    finish();

    // The stored settings, and the boxes showing the prompt the pass would run with: the user's
    // own, else the chosen model's.
    load();
    loadSavedPrompts();
    m_promptDefaultShown = defaultPrompt();
    m_negativeDefaultShown = defaultNegative();
    setPromptText(m_promptSetting.isEmpty() ? m_promptDefaultShown : m_promptSetting);
    setNegativeText(m_negativeOwn ? m_negativeDefaultShown : m_negativeSetting);
    fillPromptPicker();
    connectControls();
    connectLoraControls();
    applySettings();
    syncControls();
    // The AI Enhance models this machine has — the user's own files read by a helper in the
    // background — so the Model list has them by the time a render has finished. From the event
    // loop: the window is still being built.
    QTimer::singleShot(0, this, &EnhancePanel::listenToService);
}

void EnhancePanel::listenToService() {
    EnhanceService* models = enhanceService();
    if (models == nullptr) {
        return;
    }
    models->setKeepLoaded(m_keepLoaded->isChecked());
    if (!m_listening) {
        m_listening = true;
        connect(models, &EnhanceService::choicesChanged, this, [this] {
            fillModels();
            fillLoraPickers();
            emit settingsChanged();
        });
    }
    models->refresh();
}

// OPTIONS: how the pass is run.
void EnhancePanel::buildOptionsGroup(QFormLayout* passGroup) {
    propertyrows::ScrubRow strength =
        propertyrows::makeScrubRow(tr("Strength"),
                                   tr("How far the picture may change: low keeps closer to the render, high makes more of it "
                                      "photographic. Render AI runs the pass at it."),
                                   0, 100, 5, 0);
    m_strength = strength.box;
    m_strength->setFineStep(1);
    m_strength->setProperty("testId", QStringLiteral("render.enhance.strength"));
    strength.restore->setToolTip(tr("Back to %1").arg(kDefaultStrength));
    connect(strength.restore, &QToolButton::clicked, this, [this] { m_strength->setValue(kDefaultStrength); });
    m_strengthCaption = strength.label;
    m_strengthRestore = strength.restore;
    scrubRow(passGroup, strength);
    // THE SEED (2026-12-14): the number the model's noise is made from — a box to type it in,
    // Random for a new one, the arrow for 42 (the seed of every pass before it was a setting).
    // A whole number only, of ten digits at most; taken (cut to the range) on Enter or when the
    // box is left, and by Render AI.
    {
        const QString tip = tr("The number the AI model's noise is made from. The same render at the same settings and "
                               "seed gives the same picture; another seed gives another take on it. Random picks a new "
                               "one; Render AI runs the pass with it.");
        auto* seedField = new QWidget(this);
        auto* seedLayout = new QHBoxLayout(seedField);
        seedLayout->setContentsMargins(0, 0, 0, 0);
        seedLayout->setSpacing(6);
        m_seed = new QLineEdit(seedField);
        m_seed->setObjectName(QStringLiteral("RenderSeedEdit"));
        m_seed->setToolTip(tip);
        m_seed->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9]{0,10}")), m_seed));
        m_seed->setProperty("testId", QStringLiteral("render.enhance.seed"));
        seedLayout->addWidget(m_seed, 1);
        m_seedRandom = new QPushButton(tr("Random"), seedField);
        m_seedRandom->setObjectName(QStringLiteral("PropertyResetButton"));
        m_seedRandom->setToolTip(tr("A new seed, picked at random: another take on the picture at Render AI"));
        m_seedRandom->setProperty("testId", QStringLiteral("render.enhance.seedrandom"));
        seedLayout->addWidget(m_seedRandom);
        m_seedRestore = propertyrows::makeRestoreButton();
        m_seedRestore->setToolTip(tr("Back to 42"));
        m_seedRestore->setProperty("testId", QStringLiteral("render.enhance.seedrestore"));
        m_seedCaption = row(passGroup, tr("Seed"), propertyrows::rowWithRestore(seedField, m_seedRestore));
        m_seedCaption->setToolTip(tip);
    }
    // VARIATIONS (2026-12-16): the pass at four seeds in a row — the seed's and three at random —
    // each kept, and shown under the picture to pick from (enhancestage.h: THE RESULTS).
    {
        const QString tip = tr("Runs the AI Enhance pass four times, at the seed above and at three seeds picked at "
                               "random, one after another. The first is shown when it is made; all four are kept in a "
                               "row under the picture, and clicking one shows it (and puts its seed in the Seed box). "
                               "Takes four passes' time.");
        auto* field = new QWidget(this);
        auto* layout = new QHBoxLayout(field);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(6);
        m_variations = new QPushButton(tr("Make 4"), field);
        m_variations->setObjectName(QStringLiteral("PropertyResetButton"));
        m_variations->setToolTip(tip);
        m_variations->setProperty("testId", QStringLiteral("render.enhance.variations"));
        layout->addWidget(m_variations);
        layout->addStretch(1);
        m_variationsCaption = row(passGroup, tr("Variations"), field);
        m_variationsCaption->setToolTip(tip);
    }
    // Over an IMAGE BACKDROP: ticked, the backdrop is enhanced with the scene; unticked (the
    // default), it is kept as it was rendered (the pass's picture laid back over it by the
    // render's coverage: enhancestage.h).
    m_enhanceBackdrop = new QCheckBox(tr("Enhance backdrop"), this);
    m_enhanceBackdrop->setToolTip(tr("For a render over a backdrop picture (the Environment tab's Image mode). Ticked, "
                                     "the AI Enhance pass may change the picture too, and may redraw writing, signs and "
                                     "faces in it. Unticked, only the scene in front of it is enhanced: the picture, and "
                                     "the shadow on it, stay as rendered."));
    m_enhanceBackdrop->setProperty("testId", QStringLiteral("render.enhance.backdrop")); // (1 enhanced too, 0 kept)
    passGroup->addRow(m_enhanceBackdrop);
    // THE CLOSE-UPS: each hand and foot in view gets a pass of its own after the whole picture's
    // (enhancestage.h), laid back in over that part's flesh alone.
    m_closeups = new QCheckBox(tr("Close-ups of hands and feet"), this);
    m_closeups->setToolTip(tr("After the whole picture, each hand and foot in view is enlarged and given a pass of its own, "
                              "which adds knuckles, skin creases and nails, and laid back in over that hand's or foot's "
                              "own skin. About a second a part. A hand or foot that fills much of the picture needs none."));
    m_closeups->setProperty("testId", QStringLiteral("render.enhance.closeups"));
    passGroup->addRow(m_closeups);
    // THE FACE'S CLOSE-UP (enhancestage.h): off by default — a face is where an AI model changes
    // a character most (younger, older, another person), so it is asked for, not given.
    m_faceCloseup = new QCheckBox(tr("Close-up of the face"), this);
    m_faceCloseup->setProperty("testId", QStringLiteral("render.enhance.facecloseup"));
    passGroup->addRow(m_faceCloseup);
    // FULL RESOLUTION: a render larger than the model's own size enhanced in tiles of that size
    // (enhancestage.h, enhancetiles.h) — sharp at 4K, and longer: about a tile a model pass.
    m_fullResolution = new QCheckBox(tr("Full resolution"), this);
    m_fullResolution->setToolTip(tr("For a render larger than the model's own size (about a megapixel): ticked, the "
                                    "render is enhanced in overlapping tiles of that size and stays as sharp as it was "
                                    "rendered; each tile takes as long as a pass, so a 4K render takes 14 passes. "
                                    "Unticked, it is enhanced at the model's size and enlarged, which is quicker and "
                                    "softer. A render of the model's size is enhanced whole either way."));
    m_fullResolution->setProperty("testId", QStringLiteral("render.enhance.fullresolution"));
    passGroup->addRow(m_fullResolution);
    // KEEP THE MODEL LOADED: a Cycles render leaves the AI model on the graphics card where it
    // takes little of it (enhanceservice.h's makeRoomForRender), so the next Render AI starts at once.
    m_keepLoaded = new QCheckBox(tr("Keep the model loaded"), this);
    m_keepLoaded->setToolTip(tr("Ticked, the AI model stays on the graphics card between renders where it takes no more "
                                "than about a third of the card's memory, so the next Render AI starts at once instead "
                                "of loading the model again (a few seconds). Unticked, every render frees the card for "
                                "itself. The model is let go anyway after five minutes with nothing to do."));
    m_keepLoaded->setProperty("testId", QStringLiteral("render.enhance.keeploaded"));
    passGroup->addRow(m_keepLoaded);
}

// MODEL: which model the pass runs, and where models come from.
void EnhancePanel::buildModelGroup(QFormLayout* modelGroup) {
    m_model = new MenuPickerButton(this);
    m_model->setToolTip(tr("The AI model the pass runs: PoseStudio's standard one, or a model file of your own put in the "
                           "AI models folder's checkpoints or diffusion_models folder (Open Models Folder, below). The "
                           "folders are looked through again each time this list is opened."));
    m_model->setProperty("testId", QStringLiteral("render.enhance.model"));
    m_model->pickerMenu()->setProperty("uishot", QStringLiteral("modelmenu")); // (a script's uishot draws it)
    m_modelCaption = pickerRow(modelGroup, tr("Model"), m_model);
    // THE DEVICE (enhancepanel_device.cpp): where the pass runs — Automatic, each graphics card,
    // the processor — filled in once the helper has listed them.
    m_device = new MenuPickerButton(this);
    m_device->setProperty("testId", QStringLiteral("render.enhance.device"));
    m_device->pickerMenu()->setProperty("uishot", QStringLiteral("devicemenu"));
    m_device->pickerMenu()->setToolTipsVisible(true);
    m_deviceCaption = pickerRow(modelGroup, tr("Device"), m_device);
    // THE MODELS FOLDER: every model is in it, laid out as a ComfyUI models folder is — the
    // standard one downloaded into the folders of its parts, the user's own files put in its
    // checkpoints and diffusion_models folders (enhancemodelstore.h). A link opens it.
    auto* modelActions = new QWidget(this);
    auto* modelRow = new QHBoxLayout(modelActions);
    modelRow->setContentsMargins(0, 0, 0, 0);
    modelRow->setSpacing(8);
    m_openModels = new QPushButton(tr("Open Models Folder"), modelActions);
    m_openModels->setObjectName(QStringLiteral("RenderLinkButton"));
    m_openModels->setCursor(Qt::PointingHandCursor);
    m_openModels->setToolTip(tr("Open the AI models folder, where the model list's models are. Put a model file of your "
                                "own (.gguf or .safetensors) in its checkpoints folder, or in its diffusion_models folder if it "
                                "is a diffusion model alone, and it is in the list the next time the list is opened."));
    m_openModels->setProperty("testId", QStringLiteral("render.enhance.openmodels"));
    modelRow->addWidget(m_openModels);
    modelRow->addStretch(1);
    // ACROSS FROM IT, where to get more: Civitai's list, filtered to what the pass can run.
    m_findModels = new QPushButton(tr("Find Models on Civitai"), modelActions);
    m_findModels->setObjectName(QStringLiteral("RenderLinkButton"));
    m_findModels->setCursor(Qt::PointingHandCursor);
    m_findModels->setToolTip(tr("Opens civitai.com in your web browser, on a list of models AI Enhance can run: SD 1.5, "
                                "SDXL, Pony and Illustrious checkpoints and FLUX.2 klein 4B fine-tunes, as .safetensors or "
                                ".gguf files, the most downloaded first. Download one into the AI models folder (Open "
                                "Models Folder) and choose it in the Model list.\n\nCivitai is another company's site, and "
                                "every model there has a license of its own: read it before you use the model."));
    m_findModels->setProperty("testId", QStringLiteral("render.enhance.findmodels"));
    modelRow->addWidget(m_findModels);
    modelGroup->addRow(modelActions);
    // DOWNLOAD MODEL… stands on a row of its own under the two links, shown only while the
    // chosen model is not downloaded (beside them the row was wider than the tab's column).
    m_getModelRow = new QWidget(this);
    auto* getModelLayout = new QHBoxLayout(m_getModelRow);
    getModelLayout->setContentsMargins(0, 0, 0, 0);
    getModelLayout->addStretch(1);
    m_getModel = new QPushButton(tr("Download Model…"), m_getModelRow);
    m_getModel->setObjectName(QStringLiteral("PropertyResetButton"));
    m_getModel->setToolTip(tr("Download the AI model the pass needs (once)"));
    m_getModel->setProperty("testId", QStringLiteral("render.enhance.download"));
    getModelLayout->addWidget(m_getModel);
    modelGroup->addRow(m_getModelRow);
    m_modelForm = modelGroup;
    m_modelForm->setRowVisible(m_getModelRow, false);
}

// PROMPT: what the model is asked — the chosen model's own until it is changed — with the
// prompts the user has saved (Model's Own first) and Reset (the model's own back).
void EnhancePanel::buildPromptGroup(QFormLayout* promptGroup) {
    m_promptPicker = new MenuPickerButton(this);
    m_promptPicker->setToolTip(tr("The prompts: the chosen model's own (each model has its own: an editing model is "
                                  "given an instruction, a model of your own a description of the picture) and the ones "
                                  "you have saved. Choosing one puts it in the boxes; Render AI runs the pass with it."));
    m_promptPicker->setProperty("testId", QStringLiteral("render.enhance.promptpicker"));
    m_savePromptAction = new QAction(tr("Save Prompt As…"), this);
    m_savePromptAction->setToolTip(tr("Keep the prompt in the box under a name of your own, to choose it again later"));
    m_deletePromptAction = new QAction(tr("Delete Saved Prompt…"), this);
    m_deletePromptAction->setToolTip(tr("Forget the saved prompt that is in the box"));
    m_promptPicker->setTrailingActions({m_savePromptAction, m_deletePromptAction});
    m_promptPicker->pickerMenu()->setProperty("uishot", QStringLiteral("promptmenu"));
    m_promptCaption = pickerRow(promptGroup, tr("Saved"), m_promptPicker);

    m_prompt = new QPlainTextEdit(this);
    m_prompt->setObjectName(QStringLiteral("RenderPromptEdit"));
    m_prompt->setProperty("testId", QStringLiteral("render.enhance.prompt"));
    m_prompt->setTabChangesFocus(true);
    m_prompt->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_prompt->setFixedHeight(132); // (about eight lines; it scrolls past them)
    m_prompt->setToolTip(tr("What the AI model is asked to do with the render. Change it, or add instructions of "
                            "your own, and press Render AI (Ctrl+Enter). Reset brings back the model's own prompt."));
    m_prompt->installEventFilter(this); // (Ctrl+Enter: Render AI)
    promptGroup->addRow(m_prompt);

    // THE NEGATIVE PROMPT: what the picture should not have. It counts only in a run with
    // guidance; the standard model is given a little for it (EnhanceRecipe::negativeCfg).
    m_negativeCaption = new QLabel(tr("Negative prompt"), this);
    promptGroup->addRow(m_negativeCaption);
    m_negative = new QPlainTextEdit(this);
    m_negative->setObjectName(QStringLiteral("RenderPromptEdit"));
    m_negative->setProperty("testId", QStringLiteral("render.enhance.negative"));
    m_negative->setTabChangesFocus(true);
    m_negative->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_negative->setFixedHeight(60); // (about three lines)
    m_negative->installEventFilter(this); // (Ctrl+Enter: Render AI)
    promptGroup->addRow(m_negative);

    auto* promptActions = new QWidget(this);
    auto* promptRow = new QHBoxLayout(promptActions);
    promptRow->setContentsMargins(0, 0, 0, 0);
    promptRow->setSpacing(8);
    m_resetPrompt = new QPushButton(tr("Reset"), promptActions);
    m_resetPrompt->setObjectName(QStringLiteral("PropertyResetButton"));
    m_resetPrompt->setToolTip(tr("Go back to the chosen model's own prompt and negative prompt"));
    m_resetPrompt->setProperty("testId", QStringLiteral("render.enhance.prompt.reset"));
    promptRow->addWidget(m_resetPrompt);
    promptRow->addStretch(1);
    promptGroup->addRow(promptActions);
}

// The controls' signals. (After load(): putting the stored settings into the controls must not
// store them again.)
void EnhancePanel::connectControls() {
    // The AI Enhance pass's settings: handed to the pass, which runs only at Render AI. A Strength
    // scrubbed or typed is stored when the gesture ends; a value set from outside a gesture (a
    // script's `ui set`) is a whole gesture.
    connect(m_strength, &DragNumberBox::editingStarted, this, [this] { m_strengthEditing = true; });
    connect(m_strength, &DragNumberBox::valueChanged, this, [this](double) {
        if (!m_strengthEditing) {
            store();
            applySettings();
        }
    });
    connect(m_strength, &DragNumberBox::editingFinished, this, [this] {
        m_strengthEditing = false;
        store();
        applySettings();
    });
    // The seed: typing is a setting changed (Render AI comes back to life for it) and runs nothing;
    // Enter, leaving the box, Random and the arrow take it.
    connect(m_seed, &QLineEdit::textEdited, this, [this](const QString&) { emit settingsChanged(); });
    connect(m_seed, &QLineEdit::editingFinished, this, &EnhancePanel::takeSeedText);
    connect(m_seedRandom, &QPushButton::clicked, this, [this] {
        setSeed(static_cast<qint64>(QRandomGenerator::global()->generate())); // (32 bits: the seeds' range)
    });
    connect(m_seedRestore, &QToolButton::clicked, this, [this] { setSeed(kDefaultEnhanceSeed); });
    connect(m_variations, &QPushButton::clicked, this, &EnhancePanel::variationsRequested);
    connect(m_model, &MenuPickerButton::currentChanged, this, [this](int index) {
        if (index >= 0 && index < m_modelKeys.size() && !m_modelKeys[index].isEmpty()) {
            m_modelKey = m_modelKeys[index];
        }
        store();
        followDefaultPrompt(); // (a prompt that is the model's own follows the model)
        fillLoraPickers();     // (which LoRAs fit follows the model too)
        applySettings();
        syncControls();        // (… and what the model can do: close-ups, a negative prompt)
    });
    // The models folder is looked through again whenever the list is opened: a file put in it a
    // moment ago is in the list (once a helper has read it, in the background: the list says so).
    connect(m_model->pickerMenu(), &QMenu::aboutToShow, this, [this] {
        if (EnhanceService* models = enhanceService()) {
            models->refresh();
        }
        fillModels();
    });
    connect(m_openModels, &QPushButton::clicked, this, &EnhancePanel::openModelsFolder);
    connect(m_findModels, &QPushButton::clicked, this, &EnhancePanel::findModelsOnline);

    // The prompt row. The box's text is taken by Render AI (Ctrl+Enter), a pick or Reset: what the
    // box shows is what the pass runs with. Typing runs nothing.
    // (A prompt typed is a setting changed: Render AI comes back to life for it.)
    connect(m_prompt, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_settingPrompt) {
            syncPromptControls();
            emit settingsChanged();
        }
    });
    connect(m_negative, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_settingPrompt) {
            syncPromptControls();
            emit settingsChanged();
        }
    });
    connect(m_closeups, &QCheckBox::toggled, this, [this](bool) {
        store();
        applySettings();
    });
    connect(m_faceCloseup, &QCheckBox::toggled, this, [this](bool) {
        store();
        applySettings();
    });
    connect(m_fullResolution, &QCheckBox::toggled, this, [this](bool) {
        store();
        applySettings();
    });
    connect(m_keepLoaded, &QCheckBox::toggled, this, [this](bool) {
        store();
        applySettings(); // (the service is told: no run, no picture changes)
    });
    connect(m_device, &MenuPickerButton::currentChanged, this, [this](int index) {
        if (index >= 0 && index < m_deviceNames.size()) {
            setDevice(m_deviceNames[index]);
        }
    });
    connect(m_device->pickerMenu(), &QMenu::aboutToShow, this, [this] {
        listenToDevices(); // (a helper started to list them, if none has)
        fillDevices();
    });
    connect(m_resetPrompt, &QPushButton::clicked, this, &EnhancePanel::resetPrompt);
    connect(m_promptPicker, &MenuPickerButton::currentChanged, this, [this](int index) {
        if (index <= 0) {
            resetPrompt();
        } else if (index - 1 < m_savedPrompts.size()) {
            const SavedPrompt& saved = m_savedPrompts[index - 1];
            m_pickedPrompt = saved.name;
            setPromptText(saved.prompt);
            if (saved.hasNegative) {
                setNegativeText(saved.negative);
            }
            if (saved.hasLoras) {
                applyLoraSettings(saved.loras);
            }
            takeBoxPrompt();
        }
    });
    connect(m_savePromptAction, &QAction::triggered, this, &EnhancePanel::askSavePrompt);
    connect(m_deletePromptAction, &QAction::triggered, this, &EnhancePanel::askDeletePrompt);
    connect(m_enhanceBackdrop, &QCheckBox::toggled, this, [this](bool) {
        store();
        applySettings(); // (no run: what is shown is rebuilt with the backdrop kept, or not)
    });
    connect(m_getModel, &QPushButton::clicked, this, [this] { offerDownload(); });
}

bool EnhancePanel::eventFilter(QObject* watched, QEvent* event) {
    if ((watched == m_prompt || watched == m_negative) && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && (key->modifiers() & Qt::ControlModifier)) {
            emit renderRequested(); // (Ctrl+Enter in a prompt box: Render AI)
            return true;
        }
    }
    return RenderTabPage::eventFilter(watched, event);
}

// ---- the settings ---------------------------------------------------------------------------

// The stored settings into the controls and members. (Before connectControls: nothing here is a
// change the user made.)
void EnhancePanel::load() {
    m_strength->setValue(renderprefs::number(Constants::PREF_RENDER_ENHANCE_STRENGTH, kDefaultStrength, 0, 100));
    {
        bool         ok = false;
        const qint64 seed = renderprefs::text(Constants::PREF_RENDER_ENHANCE_SEED).toLongLong(&ok);
        m_seedSetting = ok ? std::clamp(seed, qint64(0), kMostEnhanceSeed) : kDefaultEnhanceSeed;
        m_seed->setText(QString::number(m_seedSetting));
    }
    m_modelKey = renderprefs::text(Constants::PREF_RENDER_ENHANCE_MODEL);
    m_promptSetting = renderprefs::text(Constants::PREF_RENDER_ENHANCE_PROMPT).trimmed();
    m_negativeOwn = renderprefs::flag(Constants::PREF_RENDER_ENHANCE_NEGATIVE_OWN, true);
    m_negativeSetting = m_negativeOwn ? QString() : renderprefs::text(Constants::PREF_RENDER_ENHANCE_NEGATIVE).trimmed();
    m_closeups->setChecked(renderprefs::flag(Constants::PREF_RENDER_ENHANCE_CLOSEUPS, true));
    m_faceCloseup->setChecked(renderprefs::flag(Constants::PREF_RENDER_ENHANCE_FACE_CLOSEUP, true));
    m_fullResolution->setChecked(renderprefs::flag(Constants::PREF_RENDER_ENHANCE_FULL_RESOLUTION, true));
    m_keepLoaded->setChecked(renderprefs::flag(Constants::PREF_RENDER_ENHANCE_KEEP_LOADED, true));
    m_deviceSetting = renderprefs::text(Constants::PREF_RENDER_ENHANCE_DEVICE).trimmed();
    // (Absent: the backdrop kept — the default, chosen on test renders: docs/manual/rendering.md.)
    m_enhanceBackdrop->setChecked(renderprefs::text(Constants::PREF_RENDER_ENHANCE_BACKDROP) == QLatin1String("enhance"));
    applyLoraSettings(
        lorasFromJson(QJsonDocument::fromJson(renderprefs::text(Constants::PREF_RENDER_ENHANCE_LORAS).toUtf8()).array()));
}

void EnhancePanel::store() {
    renderprefs::put(Constants::PREF_RENDER_ENHANCE_STRENGTH, static_cast<int>(m_strength->value()));
    renderprefs::put(Constants::PREF_RENDER_ENHANCE_SEED, QString::number(m_seedSetting));
    if (!m_modelKey.isEmpty()) {
        renderprefs::put(Constants::PREF_RENDER_ENHANCE_MODEL, m_modelKey);
    }
    renderprefs::put(Constants::PREF_RENDER_ENHANCE_BACKDROP,
                     m_enhanceBackdrop->isChecked() ? QStringLiteral("enhance") : QStringLiteral("keep"));
    renderprefs::put(Constants::PREF_RENDER_ENHANCE_PROMPT, m_promptSetting);
    renderprefs::put(Constants::PREF_RENDER_ENHANCE_NEGATIVE_OWN, m_negativeOwn);
    renderprefs::put(Constants::PREF_RENDER_ENHANCE_NEGATIVE, m_negativeSetting);
    renderprefs::put(Constants::PREF_RENDER_ENHANCE_CLOSEUPS, m_closeups->isChecked());
    renderprefs::put(Constants::PREF_RENDER_ENHANCE_FACE_CLOSEUP, m_faceCloseup->isChecked());
    renderprefs::put(Constants::PREF_RENDER_ENHANCE_FULL_RESOLUTION, m_fullResolution->isChecked());
    renderprefs::put(Constants::PREF_RENDER_ENHANCE_KEEP_LOADED, m_keepLoaded->isChecked());
    renderprefs::put(Constants::PREF_RENDER_ENHANCE_LORAS,
                     QString::fromUtf8(QJsonDocument(lorasToJson(loraSettings())).toJson(QJsonDocument::Compact)));
}

QString EnhancePanel::settingsKey() const {
    return settingsKeyWithSeed(seedInBox());
}

QString EnhancePanel::settingsKeyWithSeed(qint64 seed) const {
    return QStringList{QString::number(static_cast<int>(m_strength->value())), QString::number(seed), m_modelKey,
                       QString::number(m_closeups->isChecked() ? 1 : 0),
                       QString::number(m_faceCloseup->isChecked() ? 1 : 0),
                       // (Full resolution is not here: it changes the picture only of a render it
                       // tiles, which the window's key adds — RenderWindow::enhanceKey.)
                       QString::number(m_enhanceBackdrop->isChecked() ? 1 : 0), m_prompt->toPlainText().trimmed(),
                       m_negative->toPlainText().trimmed(), loraKeyText(),
                       // (… and the chosen model's own settings: its .json edited is another picture.)
                       helperPresent() ? EnhanceStage::recipeMarkFor(m_modelKey) : QString()}
        .join(QChar(0x1f)); // (a separator no prompt holds)
}

void EnhancePanel::takeBoxes() {
    takeSeedText();
    takeBoxPrompt();
}

void EnhancePanel::applySettings() {
    EnhanceSettings settings;
    settings.strength = static_cast<int>(m_strength->value());
    settings.seed = m_seedSetting;
    settings.modelKey = m_modelKey;
    settings.prompt = m_promptSetting;
    settings.negativeIsOwn = m_negativeOwn;
    settings.negative = m_negativeSetting;
    settings.keepBackdrop = !m_enhanceBackdrop->isChecked();
    settings.closeups = m_closeups->isChecked();
    settings.faceCloseup = m_faceCloseup->isChecked();
    settings.fullResolution = m_fullResolution->isChecked();
    settings.device = m_deviceSetting;
    settings.loras = loraSettings();
    if (EnhanceService* service = existingEnhanceService()) {
        service->setKeepLoaded(m_keepLoaded->isChecked());
    }
    m_stage->setSettings(settings);
    emit settingsChanged();
}

qint64 EnhancePanel::seedInBox() const {
    bool         ok = false;
    const qint64 typed = m_seed->text().trimmed().toLongLong(&ok);
    return ok ? std::clamp(typed, qint64(0), kMostEnhanceSeed) : m_seedSetting;
}

void EnhancePanel::takeSeedText() {
    setSeed(seedInBox());
}

void EnhancePanel::showResultSettings(int strength, qint64 seed) {
    if (strength >= 0 && static_cast<int>(m_strength->value()) != strength) {
        m_strength->setValue(strength); // (stored and handed to the pass by its own valueChanged)
    }
    if (seed >= 0) {
        setSeed(seed);
    }
}

void EnhancePanel::setSeed(qint64 seed) {
    m_seedSetting = std::clamp(seed, qint64(0), kMostEnhanceSeed);
    const QString shown = QString::number(m_seedSetting);
    if (m_seed->text() != shown) {
        m_seed->setText(shown); // (the number taken, as it is: "007" is 7, past the range its end)
    }
    store();
    applySettings(); // (nothing runs: Render AI does; the Render button looks again)
}

// What follows the chosen model and the service's list (the header says what).
void EnhancePanel::syncControls() {
    const bool helper = helperPresent();
    // In a copy without the AI Enhance helper the whole tab is greyed (Render AI's tooltip says why).
    m_strengthCaption->setEnabled(helper);
    m_strength->setEnabled(helper);
    m_strengthRestore->setEnabled(helper);
    m_seedCaption->setEnabled(helper);
    m_seed->setEnabled(helper);
    m_seedRandom->setEnabled(helper);
    m_seedRestore->setEnabled(helper);
    m_variationsCaption->setEnabled(helper);
    m_variations->setEnabled(helper);
    m_modelCaption->setEnabled(helper);
    m_model->setEnabled(helper);
    m_enhanceBackdrop->setEnabled(helper);
    m_fullResolution->setEnabled(helper);
    m_keepLoaded->setEnabled(helper);
    m_deviceCaption->setEnabled(helper);
    m_device->setEnabled(helper);
    fillDevices(); // (the chosen model's fit on each device: "(low memory)", the row's tooltip)
    m_openModels->setEnabled(helper);
    m_findModels->setEnabled(helper);
    m_openLoras->setEnabled(helper);
    m_promptCaption->setEnabled(helper);
    m_promptPicker->setEnabled(helper);
    m_prompt->setEnabled(helper);
    m_modelForm->setRowVisible(m_getModelRow, helper && !wantedDownload().isEmpty());
    {
        // (The LoRAs the chosen model's maker means are another model's when another is chosen:
        // the link follows the Model list, and is greyed for a kind of model Civitai has no LoRAs
        // of that the pass can use.)
        QStringList bases;
        const bool  loraPage = helper && !lorasPageForModel(&bases).isEmpty();
        m_findLoras->setEnabled(loraPage);
        m_findLoras->setToolTip(
            loraPage ? tr("Opens civitai.com in your web browser, on the LoRAs made for the model chosen above "
                          "(Civitai's %1), the most downloaded first. Download one into the loras folder (Open "
                          "LoRAs Folder) and choose it in a LoRA slot.\n\nCivitai is another company's site, and "
                          "every LoRA there has a license of its own: read it before you use the LoRA.")
                           .arg(bases.join(QStringLiteral(", ")))
                     : tr("Civitai has no LoRAs AI Enhance can use for the kind of model chosen above."));
    }
    const bool closeups = helper && modelMakesCloseups();
    m_closeups->setEnabled(closeups);
    m_closeups->setToolTip(closeups || !helper
                               ? tr("After the whole picture, each hand and foot in view is enlarged and given a pass of its "
                                    "own, which adds knuckles, skin creases and nails, and laid back in over that hand's or "
                                    "foot's own skin. About a second a part. A hand or foot that fills much of the picture "
                                    "needs none.")
                               : tr("The chosen model makes no close-ups (a model of your own can be given them in the .json "
                                    "file beside it: see the manual)."));
    const bool face = helper && modelMakesFaceCloseup();
    m_faceCloseup->setEnabled(face);
    m_faceCloseup->setToolTip(face || !helper
                                  ? tr("After the whole picture, the face is enlarged from the render and given a pass of "
                                       "its own, gentler than the whole picture's, and laid back in over the face's own "
                                       "skin. A face small in the picture is the one the whole pass changes most (its eyes, "
                                       "its skin tone, its age); its close-up draws the same face sharply and keeps the "
                                       "character's own. About a second. A face that fills much of the picture gets none "
                                       "(the whole pass already sees it at its size).")
                                  : tr("The chosen model makes no close-up of the face (a model of your own can be given one in "
                                       "the .json file beside it: see the manual)."));
    const bool negative = helper && negativeTakesEffect();
    m_negativeCaption->setEnabled(negative);
    m_negative->setEnabled(negative);
    m_negative->setToolTip(!helper || negative
                               ? tr("What the picture should not have: for example \"blemishes, spots, wrinkles\", which "
                                    "keeps the marks the pass can add off a face. With a negative prompt the pass takes "
                                    "about twice as long. Render AI (Ctrl+Enter) runs the pass with it.")
                               : tr("The chosen model runs without guidance, so a negative prompt has no effect on it."));
    m_negativeCaption->setToolTip(m_negative->toolTip());
    syncPromptControls(); // (Reset: by the boxes, and by the rows' own state just set)
    syncLoraControls();
}

} // namespace pose
