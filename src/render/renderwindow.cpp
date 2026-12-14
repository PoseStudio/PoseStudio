// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderwindow.cpp
 * @brief The Render window. See renderwindow.h.
 */

#include "renderwindow.h"

#include "civitailinks.h"
#include "constants.h"
#include "dragnumberbox.h"
#include "enhancedownloaddialog.h"
#include "enhanceservice.h"
#include "enhancestage.h"
#include "menupickerbutton.h"
#include "pathrules.h"
#include "preferencesmanager.h"
#include "propertyrows.h"
#include "runmode.h"

#include <QAction>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpressionValidator>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QToolButton>
#include <QApplication>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>

namespace pose {

namespace {

/// The one Render window of the process (see RenderWindow::open).
QPointer<RenderWindow> g_window;

/// The size presets, in the picker's order; the first follows the viewport.
struct SizePreset {
    const char* label;
    int         width;
    int         height;
    bool        separatorAfter;
};
const SizePreset kSizes[] = {
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "Viewport Size"), 0, 0, true},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "1280 × 720  (HD)"), 1280, 720, false},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "1920 × 1080  (Full HD)"), 1920, 1080, false},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "2560 × 1440  (QHD)"), 2560, 1440, false},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "3840 × 2160  (4K)"), 3840, 2160, true},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "1080 × 1080  (Square)"), 1080, 1080, false},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "2048 × 2048  (Square)"), 2048, 2048, true},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "1080 × 1350  (Portrait 4:5)"), 1080, 1350, false},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "1080 × 1920  (Portrait 9:16)"), 1080, 1920, false},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "2160 × 3840  (Portrait 4K)"), 2160, 3840, false},
};
constexpr int kSizeCount = static_cast<int>(sizeof(kSizes) / sizeof(kSizes[0]));

constexpr int kDefaultSamples = 256;

QString minutesSeconds(double seconds) {
    const int total = static_cast<int>(seconds + 0.5);
    return QStringLiteral("%1:%2").arg(total / 60).arg(total % 60, 2, 10, QLatin1Char('0'));
}

/// What the picture area says while there is nothing to show and nothing rendering.
QString idleHint() {
    return RenderWindow::tr("Press Render (F12) to render the scene as the viewport frames it.");
}

/// The busy pointer for as long as one of these lives: the window is at work on the GUI thread
/// (a capture, an engine being stopped, a large file being encoded) and takes no click meanwhile.
struct BusyPointer {
    BusyPointer() { QApplication::setOverrideCursor(Qt::BusyCursor); }
    ~BusyPointer() { QApplication::restoreOverrideCursor(); }
    BusyPointer(const BusyPointer&) = delete;
    BusyPointer& operator=(const BusyPointer&) = delete;
};

/// Whether this copy has the AI Enhance helper beside it. Asked ONCE: the answer is two lookups in
/// the file system, and the status line asked eight times an update — ten updates a second while a
/// render runs.
bool enhanceHelperPresent() {
    static const bool present = EnhanceService::helperPresent();
    return present;
}

} // namespace

/// The picture, FITTED into the widget — reduced or enlarged to fill it with a margin, its
/// proportions kept (a small render reads better filling the view than at 1:1) — over the
/// window's dark field; a checkerboard shows through a transparent render.
class RenderImageView : public QWidget {
public:
    explicit RenderImageView(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("RenderImageView"));
        setMinimumSize(320, 200);
    }
    /// @p transparent: the picture has a transparent background (its alpha is coverage) — the
    /// checkerboard is drawn under it. (The picture's FORMAT cannot say: it always has an alpha
    /// channel, opaque for an ordinary render — and a checkerboard under an opaque picture is
    /// thousands of rectangles painted to be covered, at every repaint.)
    void setImage(const QImage& image, bool transparent = false) {
        m_image = image;
        m_transparent = transparent;
        update();
    }
    void setHint(const QString& hint) {
        m_hint = hint;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(0x14, 0x15, 0x16));
        if (m_image.isNull()) {
            painter.setPen(QColor(0x8a, 0x8b, 0x8e));
            painter.drawText(rect().adjusted(24, 24, -24, -24), Qt::AlignCenter | Qt::TextWordWrap, m_hint);
            return;
        }
        const QSize  fitted = m_image.size().scaled(size() - QSize(16, 16), Qt::KeepAspectRatio);
        const QRect  target(QPoint((width() - fitted.width()) / 2, (height() - fitted.height()) / 2), fitted);
        if (m_transparent) {
            const int cell = 10;
            for (int y = target.top(); y <= target.bottom(); y += cell) {
                for (int x = target.left(); x <= target.right(); x += cell) {
                    const bool light = (((x - target.left()) / cell) + ((y - target.top()) / cell)) % 2 == 0;
                    painter.fillRect(QRect(x, y, cell, cell).intersected(target), light ? QColor(0x4a, 0x4b, 0x4d) : QColor(0x38, 0x39, 0x3b));
                }
            }
        }
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter.drawImage(target, m_image);
    }

private:
    QImage  m_image;
    bool    m_transparent = false;
    QString m_hint;
};

/// A page of the window's settings tabs, built as the main window's properties tabs are
/// (propertyrows.h): a scroll column marked as a properties tab — the style sheet's pane, labels
/// and checkboxes — titled groups, and ONE LABEL COLUMN over its groups, aligned at the page's
/// first show (alignLabelColumn says why then and not at construction).
class RenderTabPage : public QWidget {
public:
    RenderTabPage(const QString& name, QWidget* parent) : QWidget(parent) {
        setObjectName(name);
        m_scroll = propertyrows::makeScrollColumn(this, name + QStringLiteral("Content"), 12);
    }
    /// A titled group (#PropertyGroup) with a form inside, appended to the page.
    QFormLayout* group(const QString& title) { return propertyrows::addGroup(m_scroll.column, title); }
    /// A labelled row of @p form; the label joins the page's label column. Returns the label.
    QLabel* row(QFormLayout* form, const QString& label, QWidget* field) {
        auto* caption = new QLabel(label);
        caption->setToolTip(field->toolTip());
        m_labels.add(caption);
        form->addRow(caption, field);
        return caption;
    }
    /// A scrub row (propertyrows::makeScrubRow) added to @p form, its label in the column.
    void scrubRow(QFormLayout* form, const propertyrows::ScrubRow& scrub) {
        m_labels.add(scrub.label);
        form->addRow(scrub.label, scrub.field);
    }
    /// A grey hint line under a group's rows (word-wrapped; #PropertyHint).
    static QLabel* hint(QFormLayout* form, const QString& text = QString()) {
        auto* line = new QLabel(text);
        propertyrows::styleHint(line);
        line->setWordWrap(true);
        form->addRow(line);
        return line;
    }
    /// The page's last step: the groups pushed up, the content handed to the scroll area.
    void finish() {
        m_scroll.column->addStretch(1);
        m_scroll.finish();
    }

protected:
    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        m_labels.alignOnce();
    }

private:
    propertyrows::ScrollColumn m_scroll;
    propertyrows::LabelColumn  m_labels;
};

RenderWindow* RenderWindow::open(QWidget* owner) {
    if (g_window.isNull()) {
        g_window = new RenderWindow(owner);
    }
    g_window->show();
    g_window->raise();
    g_window->activateWindow();
    return g_window;
}

RenderWindow::RenderWindow(QWidget* owner)
    : QWidget(owner, Qt::Window) {
    setObjectName(QStringLiteral("RenderWindow"));
    setProperty("testId", QStringLiteral("render.window"));
    setWindowTitle(tr("Render"));
    setAttribute(Qt::WA_DeleteOnClose, false); // (one window per app: hidden, not destroyed, on close)
    resize(1400, 860);
    m_engineInstalled = RenderSession::engineInstalled(); // (a folder listing: nothing is loaded)

    // The picture on the left and, on the right, the settings' tab column with the footer of
    // buttons under it — the main window's layout — over the status line.
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    auto* split = new QSplitter(Qt::Horizontal, this);
    split->setObjectName(QStringLiteral("RenderSplitter"));
    split->setChildrenCollapsible(false);
    m_view = new RenderImageView(split); // the picture
    auto* side = new QWidget(split);    // the tab column and its footer
    side->setObjectName(QStringLiteral("RenderSide"));
    auto* sideColumn = new QVBoxLayout(side);
    sideColumn->setContentsMargins(0, 0, 0, 0);
    sideColumn->setSpacing(0);
    m_tabs = new QTabWidget(side);
    m_tabs->setObjectName(QStringLiteral("RenderTabs"));
    m_tabs->setTabPosition(QTabWidget::West); // (the main window's side panel)
    m_tabs->setProperty("testId", QStringLiteral("render.tabs"));
    m_tabs->addTab(buildCyclesTab(), tr("Cycles"));
    m_tabs->addTab(buildEnhanceTab(), tr("AI Enhance"));
    sideColumn->addWidget(m_tabs, 1);
    sideColumn->addWidget(buildFooter());
    split->addWidget(m_view);
    split->addWidget(side);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 0);
    split->setSizes({970, 430});
    outer->addWidget(split, 1);
    outer->addWidget(buildStatusBar());

    m_device->setItems({{QStringLiteral("—"), false, QString()}}); // (until the engine has been asked: ensureDevices)
    m_stage = m_session.enhanceStage();
    loadSettings();
    loadSavedPrompts();
    m_promptDefaultShown = defaultPrompt();
    m_negativeDefaultShown = defaultNegative();
    setPromptText(m_promptSetting.isEmpty() ? m_promptDefaultShown : m_promptSetting);
    setNegativeText(m_negativeOwn ? m_negativeDefaultShown : m_negativeSetting);
    fillPromptPicker();
    connectControls();
    applyEnhanceSettings();
    // THE STAMP'S POLL: the scene changes in the main window, which tells this one nothing — four
    // times a second while this window is shown, the Render button looks again (syncRenderButton:
    // a few dozen numbers read off the scene).
    m_stampPoll = new QTimer(this);
    m_stampPoll->setInterval(250);
    connect(m_stampPoll, &QTimer::timeout, this, &RenderWindow::syncRenderButton);

    m_view->setHint(idleHint());
    showStatus();
    // The engine's devices, if this window is for a Cycles render — asked from the event loop, so
    // that whoever opened the window can first say which tab it is for (MenuManager::renderImage
    // brings the Cycles tab forward; a window opened on its Cartoon tab — Render → Cartoon
    // Settings…, or the tab shown last — never loads Cycles).
    QTimer::singleShot(0, this, [this] {
        if (m_tabs->currentIndex() == static_cast<int>(Tab::Cycles)) {
            ensureDevices();
            showStatus();
        }
        // The AI Enhance models this machine has — the user's own files read by a helper in the
        // background — so the Model picker lists them by the time a render has finished.
        if (enhanceHelperPresent()) {
            if (EnhanceService* service = EnhanceService::instance()) {
                if (!m_enhanceListening) {
                    m_enhanceListening = true;
                    connect(service, &EnhanceService::choicesChanged, this, [this] {
                        fillEnhanceModels();
                        fillLoraPickers();
                        showStatus();
                    });
                }
                service->refresh();
            }
        }
    });
}

void RenderWindow::setStampSource(StampSource source) {
    m_stamp = std::move(source);
    syncRenderButton();
}

void RenderWindow::setCartoonPanel(QWidget* panel) {
    if (panel == nullptr || m_cartoonPanel != nullptr) {
        return;
    }
    m_cartoonPanel = panel;
    m_tabs->addTab(panel, tr("Cartoon")); // (reparented: the window owns it)
    // The tab shown last, now that every tab is there (loadSettings could not show the Cartoon tab
    // before it existed).
    bool      ok = false;
    const int last = PreferencesManager::instance().getValue(Constants::PREF_RENDER_TAB).toString().toInt(&ok);
    if (ok && last == static_cast<int>(Tab::Cartoon)) {
        m_tabs->setCurrentIndex(last);
    }
}

void RenderWindow::showTab(Tab tab) {
    const int index = static_cast<int>(tab);
    if (index < m_tabs->count()) {
        m_tabs->setCurrentIndex(index);
    }
}

QLabel* RenderWindow::addPickerRow(RenderTabPage* page, QFormLayout* form, const QString& label, MenuPickerButton* picker) {
    propertyrows::stylePickerField(picker); // (the properties tabs' picker field: the Cartoon tab's Style, the Environment's Mode)
    return page->row(form, label, picker);
}

// THE FOOTER under the tab column: what acts on the picture — Render, Compare (the AI Enhance
// pass's picture against the render's own, while held), Save Image — the buttons sharing the
// column's width, Render a little apart. A running render is stopped with Esc (keyPressEvent).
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
    m_compare->setToolTip(tr("Hold to see the render as it was before the AI Enhance pass"));
    m_compare->setProperty("testId", QStringLiteral("render.enhance.compare"));
    bar->addWidget(m_compare, 1);

    m_save = new QPushButton(tr("Save Image…"), footer);
    m_save->setObjectName(QStringLiteral("RenderSaveButton"));
    m_save->setToolTip(tr("Save the image: PNG or JPEG as shown, or EXR with the renderer's full linear range (Ctrl+S)"));
    m_save->setProperty("testId", QStringLiteral("render.save"));
    bar->addWidget(m_save, 1);
    return footer;
}

// THE CYCLES TAB: the path tracer's own settings (Options) and what the picture is (Image — the
// Cartoon render's size and transparency too: the Cartoon tab has no Image group of its own).
QWidget* RenderWindow::buildCyclesTab() {
    auto* page = new RenderTabPage(QStringLiteral("RenderSettingsPanel"), this);

    // --- Options ---
    QFormLayout* cyclesGroup = page->group(tr("Options"));
    propertyrows::ScrubRow samples =
        propertyrows::makeScrubRow(tr("Samples"),
                                   tr("How many light paths are traced per pixel: more is cleaner and takes longer. "
                                      "With denoising on, 64 to 256 is usually enough."),
                                   1, 4096, 8, 0);
    m_samples = samples.box;
    m_samples->setFineStep(1);
    m_samples->setScrubSpan(1024);
    m_samples->setProperty("testId", QStringLiteral("render.samples"));
    samples.restore->setToolTip(tr("Back to %1").arg(kDefaultSamples));
    connect(samples.restore, &QToolButton::clicked, this, [this] {
        m_samples->setValue(kDefaultSamples);
        storeSettings();
    });
    m_samplesLabel = samples.label;
    m_samplesRestore = samples.restore;
    page->scrubRow(cyclesGroup, samples);
    m_device = new MenuPickerButton(page);
    m_device->setToolTip(tr("What renders: a graphics card is many times faster than the processor."));
    m_device->setProperty("testId", QStringLiteral("render.device"));
    m_deviceLabel = addPickerRow(page, cyclesGroup, tr("Device"), m_device);
    m_denoise = new QCheckBox(tr("Denoise"), page);
    m_denoise->setToolTip(tr("Clean the finished image of the grain that is left at this many samples"));
    m_denoise->setProperty("testId", QStringLiteral("render.denoise"));
    cyclesGroup->addRow(m_denoise);

    // --- Image ---
    QFormLayout* imageGroup = page->group(tr("Image"));
    m_size = new MenuPickerButton(page);
    m_size->setToolTip(tr("The image's size in pixels — a Cycles render's and a Cartoon render's. Viewport Size renders "
                          "exactly what the viewport frames."));
    m_size->setProperty("testId", QStringLiteral("render.size"));
    QList<MenuPickerButton::Item> sizes;
    for (const SizePreset& preset : kSizes) {
        sizes.append({tr(preset.label), preset.separatorAfter, QString()});
    }
    m_size->setItems(sizes);
    addPickerRow(page, imageGroup, tr("Size"), m_size);
    m_transparent = new QCheckBox(tr("Transparent background"), page);
    m_transparent->setToolTip(tr("Leave the background out: the saved image is transparent where the scene is not "
                                 "(PNG and EXR keep it). For a Cartoon render too."));
    m_transparent->setProperty("testId", QStringLiteral("render.transparent"));
    imageGroup->addRow(m_transparent);

    page->finish();
    return page;
}

// THE AI ENHANCE TAB: the model the pass runs, its Strength, backdrop and close-ups, and its
// prompt — the chosen model's own until it is changed — with the prompts the user has saved
// (Model's Own first) and Reset (the model's own back). Always live: nothing here runs the pass,
// the footer's Render AI does, with what the tab holds then.
QWidget* RenderWindow::buildEnhanceTab() {
    auto* page = new RenderTabPage(QStringLiteral("RenderEnhancePanel"), this);

    // --- Model --- (made first: it is the tab's first group)
    QFormLayout* modelGroup = page->group(tr("Model"));

    // --- LoRAs --- (THE LORAS in renderwindow.h)
    buildLoraRows(page, page->group(tr("LoRAs")));

    // --- Options ---
    QFormLayout* passGroup = page->group(tr("Options"));
    propertyrows::ScrubRow strength =
        propertyrows::makeScrubRow(tr("Strength"),
                                   tr("How far the picture may change: low keeps closer to the render, high makes more of it "
                                      "photographic. Render AI runs the pass at it."),
                                   0, 100, 5, 0);
    m_strength = strength.box;
    m_strength->setFineStep(1);
    m_strength->setProperty("testId", QStringLiteral("render.enhance.strength"));
    strength.restore->setToolTip(tr("Back to 50"));
    connect(strength.restore, &QToolButton::clicked, this, [this] { m_strength->setValue(50); });
    m_strengthCaption = strength.label;
    m_strengthRestore = strength.restore;
    page->scrubRow(passGroup, strength);
    // THE SEED (2026-12-14): the number the model's noise is made from — a box to type it in,
    // Random for a new one, the arrow for 42 (the seed of every pass before it was a setting).
    // A whole number only, of ten digits at most; taken (cut to the range) on Enter or when the
    // box is left, and by Render AI.
    {
        const QString tip = tr("The number the AI model's noise is made from. The same render at the same settings and "
                               "seed gives the same picture; another seed gives another take on it. Random picks a new "
                               "one; Render AI runs the pass with it.");
        auto* seedField = new QWidget(page);
        auto* seedRow = new QHBoxLayout(seedField);
        seedRow->setContentsMargins(0, 0, 0, 0);
        seedRow->setSpacing(6);
        m_seed = new QLineEdit(seedField);
        m_seed->setObjectName(QStringLiteral("RenderSeedEdit"));
        m_seed->setToolTip(tip);
        m_seed->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9]{0,10}")), m_seed));
        m_seed->setProperty("testId", QStringLiteral("render.enhance.seed"));
        seedRow->addWidget(m_seed, 1);
        m_seedRandom = new QPushButton(tr("Random"), seedField);
        m_seedRandom->setObjectName(QStringLiteral("PropertyResetButton"));
        m_seedRandom->setToolTip(tr("A new seed, picked at random: another take on the picture at Render AI"));
        m_seedRandom->setProperty("testId", QStringLiteral("render.enhance.seedrandom"));
        seedRow->addWidget(m_seedRandom);
        m_seedRestore = propertyrows::makeRestoreButton();
        m_seedRestore->setToolTip(tr("Back to 42"));
        m_seedRestore->setProperty("testId", QStringLiteral("render.enhance.seedrestore"));
        m_seedCaption = page->row(passGroup, tr("Seed"), propertyrows::rowWithRestore(seedField, m_seedRestore));
        m_seedCaption->setToolTip(tip);
    }
    // Over an IMAGE BACKDROP: ticked, the backdrop is enhanced with the scene; unticked (the
    // default), it is kept as it was rendered (the pass's picture laid back over it by the
    // render's coverage: enhancestage.h).
    m_enhanceBackdrop = new QCheckBox(tr("Enhance backdrop"), page);
    m_enhanceBackdrop->setToolTip(tr("For a render over a backdrop picture (the Environment tab's Image mode). Ticked, "
                                     "the AI Enhance pass may change the picture too, and may redraw writing, signs and "
                                     "faces in it. Unticked, only the scene in front of it is enhanced: the picture, and "
                                     "the shadow on it, stay as rendered."));
    m_enhanceBackdrop->setProperty("testId", QStringLiteral("render.enhance.backdrop")); // (1 enhanced too, 0 kept)
    passGroup->addRow(m_enhanceBackdrop);
    // THE CLOSE-UPS: each hand and foot in view gets a pass of its own after the whole picture's
    // (enhancestage.h), laid back in over that part's flesh alone.
    m_closeups = new QCheckBox(tr("Close-ups of hands and feet"), page);
    m_closeups->setToolTip(tr("After the whole picture, each hand and foot in view is enlarged and given a pass of its own, "
                              "which adds knuckles, skin creases and nails, and laid back in over that hand's or foot's "
                              "own skin. About a second a part. A hand or foot that fills much of the picture needs none."));
    m_closeups->setProperty("testId", QStringLiteral("render.enhance.closeups"));
    passGroup->addRow(m_closeups);

    // (The Model group's rows: the group stands above Options.)
    m_model = new MenuPickerButton(page);
    m_model->setToolTip(tr("The AI model the pass runs: PoseStudio's standard one, or a model file of your own put in the "
                           "AI models folder's checkpoints or diffusion_models folder (Open Models Folder, below). The "
                           "folders are looked through again each time this list is opened."));
    m_model->setProperty("testId", QStringLiteral("render.enhance.model"));
    m_model->pickerMenu()->setProperty("uishot", QStringLiteral("modelmenu")); // (a script's uishot draws it)
    m_modelCaption = addPickerRow(page, modelGroup, tr("Model"), m_model);
    // THE MODELS FOLDER: every model is in it, laid out as a ComfyUI models folder is — the
    // standard one downloaded into the folders of its parts, the user's own files put in its
    // checkpoints and diffusion_models folders (enhancemodelstore.h). A link opens it.
    auto* modelActions = new QWidget(page);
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
    m_getModelRow = new QWidget(page);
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

    // --- Prompt ---
    QFormLayout* promptGroup = page->group(tr("Prompt"));
    m_promptPicker = new MenuPickerButton(page);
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
    m_promptCaption = addPickerRow(page, promptGroup, tr("Saved"), m_promptPicker);

    m_prompt = new QPlainTextEdit(page);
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
    m_negativeCaption = new QLabel(tr("Negative prompt"), page);
    promptGroup->addRow(m_negativeCaption);
    m_negative = new QPlainTextEdit(page);
    m_negative->setObjectName(QStringLiteral("RenderPromptEdit"));
    m_negative->setProperty("testId", QStringLiteral("render.enhance.negative"));
    m_negative->setTabChangesFocus(true);
    m_negative->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_negative->setFixedHeight(60); // (about three lines)
    m_negative->installEventFilter(this); // (Ctrl+Enter: Render AI)
    promptGroup->addRow(m_negative);

    auto* promptActions = new QWidget(page);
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

    page->finish();
    return page;
}

// THE LORAS: a slot a picker (None, the LoRAs of the loras folder) and a weight row.
void RenderWindow::buildLoraRows(RenderTabPage* page, QFormLayout* form) {
    for (int i = 0; i < kLoraSlots; ++i) {
        LoraSlot& slot = m_loraSlots[static_cast<std::size_t>(i)];
        slot.picker = new MenuPickerButton(page);
        slot.picker->setToolTip(tr("A LoRA the pass is run with: a small file that teaches the AI model a style, a look or a "
                                   "subject. Put LoRA files in the loras folder (Open LoRAs Folder, below). Only a LoRA made "
                                   "for the chosen model can be chosen; the list is looked through again each time it is "
                                   "opened."));
        slot.picker->setProperty("testId", QStringLiteral("render.enhance.lora"));
        slot.picker->pickerMenu()->setProperty("uishot", QStringLiteral("loramenu%1").arg(i + 1));
        slot.caption = addPickerRow(page, form, tr("LoRA %1").arg(i + 1), slot.picker);

        propertyrows::ScrubRow weight =
            propertyrows::makeScrubRow(tr("Weight (%)"),
                                       tr("How strongly the LoRA acts: 100 is as it was trained (an author's weight of 0.8 is "
                                          "80 here). Lower it when the LoRA changes the picture too much."),
                                       0, kMostLoraWeightPercent, 5, 0);
        slot.weight = weight.box;
        slot.weight->setFineStep(1);
        slot.weight->setValue(100);
        slot.weight->setProperty("testId", QStringLiteral("render.enhance.loraweight"));
        slot.weightCaption = weight.label;
        slot.weightRestore = weight.restore;
        page->scrubRow(form, weight);
    }
    // THE LORAS FOLDER (the models folder's `loras`, enhancemodelstore.h): the LoRA lists' files
    // are in it. A link opens it.
    auto* loraActions = new QWidget(page);
    auto* loraRow = new QHBoxLayout(loraActions);
    loraRow->setContentsMargins(0, 0, 0, 0);
    m_openLoras = new QPushButton(tr("Open LoRAs Folder"), loraActions);
    m_openLoras->setObjectName(QStringLiteral("RenderLinkButton"));
    m_openLoras->setCursor(Qt::PointingHandCursor);
    m_openLoras->setToolTip(tr("Open the AI models folder's loras folder, where the LoRA lists' LoRAs are. Put a LoRA file in "
                               "it (.safetensors or .gguf) and it is in the lists the next time a list is opened."));
    m_openLoras->setProperty("testId", QStringLiteral("render.enhance.openloras"));
    loraRow->addWidget(m_openLoras);
    loraRow->addStretch(1);
    // ACROSS FROM IT, where to get more: Civitai's LoRAs for the model chosen (its tooltip, set
    // with the model, says which base models those are).
    m_findLoras = new QPushButton(tr("Find LoRAs on Civitai"), loraActions);
    m_findLoras->setObjectName(QStringLiteral("RenderLinkButton"));
    m_findLoras->setCursor(Qt::PointingHandCursor);
    m_findLoras->setProperty("testId", QStringLiteral("render.enhance.findloras"));
    loraRow->addWidget(m_findLoras);
    form->addRow(loraActions);
}

// The status line: what the render is doing, the engine's name, the progress bar.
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
    m_engineText = new QLabel(statusBar);
    m_engineText->setObjectName(QStringLiteral("RenderEngineText"));
    m_progress = new QProgressBar(statusBar);
    m_progress->setObjectName(QStringLiteral("RenderProgress"));
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(false);
    m_progress->setFixedWidth(220);
    m_progress->setFixedHeight(8);
    statusLayout->addWidget(m_statusText, 1);
    statusLayout->addWidget(m_engineText);
    statusLayout->addWidget(m_progress);
    return statusBar;
}

// The controls' and the session's signals. (After loadSettings: putting the stored settings into
// the controls must not store them again.)
void RenderWindow::connectControls() {
    connect(m_render, &QPushButton::clicked, this, &RenderWindow::startRender);
    connect(m_save, &QPushButton::clicked, this, &RenderWindow::saveImage);
    // (Each setting also changes what a render would make: the Render button looks again.)
    connect(m_size, &MenuPickerButton::currentChanged, this, [this](int) {
        storeSettings();
        syncRenderButton();
    });
    connect(m_device, &MenuPickerButton::currentChanged, this, [this](int) {
        storeSettings();
        syncRenderButton();
    });
    connect(m_samples, &DragNumberBox::valueChanged, this, [this](double) { syncRenderButton(); });
    connect(m_samples, &DragNumberBox::editingFinished, this, [this] { storeSettings(); });
    connect(m_denoise, &QCheckBox::toggled, this, [this](bool) {
        storeSettings();
        syncRenderButton();
    });
    connect(m_transparent, &QCheckBox::toggled, this, [this](bool) {
        storeSettings();
        syncRenderButton();
    });

    // The AI Enhance pass's settings: handed to the pass, which runs only at Render AI. A Strength
    // scrubbed or typed is stored when the gesture ends; a value set from outside a gesture (a
    // script's `ui set`) is a whole gesture.
    connect(m_strength, &DragNumberBox::editingStarted, this, [this] { m_strengthEditing = true; });
    connect(m_strength, &DragNumberBox::valueChanged, this, [this](double) {
        if (!m_strengthEditing) {
            storeSettings();
            applyEnhanceSettings();
        }
    });
    connect(m_strength, &DragNumberBox::editingFinished, this, [this] {
        m_strengthEditing = false;
        storeSettings();
        applyEnhanceSettings();
    });
    // The seed: typing is a setting changed (Render AI comes back to life for it) and runs nothing;
    // Enter, leaving the box, Random and the arrow take it.
    connect(m_seed, &QLineEdit::textEdited, this, [this](const QString&) { syncRenderButton(); });
    connect(m_seed, &QLineEdit::editingFinished, this, &RenderWindow::takeSeedText);
    connect(m_seedRandom, &QPushButton::clicked, this, [this] {
        setSeed(static_cast<qint64>(QRandomGenerator::global()->generate())); // (32 bits: the seeds' range)
    });
    connect(m_seedRestore, &QToolButton::clicked, this, [this] { setSeed(kDefaultEnhanceSeed); });
    connect(m_model, &MenuPickerButton::currentChanged, this, [this](int index) {
        if (index >= 0 && index < m_modelKeys.size() && !m_modelKeys[index].isEmpty()) {
            m_modelKey = m_modelKeys[index];
        }
        storeSettings();
        followDefaultPrompt(); // (a prompt that is the model's own follows the model)
        fillLoraPickers();     // (which LoRAs fit follows the model too)
        applyEnhanceSettings();
    });
    // The models folder is looked through again whenever the list is opened: a file put in it a
    // moment ago is in the list (once a helper has read it, in the background: the list says so).
    connect(m_model->pickerMenu(), &QMenu::aboutToShow, this, [this] {
        if (enhanceHelperPresent()) {
            if (EnhanceService* service = EnhanceService::instance()) {
                service->refresh();
            }
        }
        fillEnhanceModels();
    });
    connect(m_openModels, &QPushButton::clicked, this, &RenderWindow::openModelsFolder);
    connect(m_findModels, &QPushButton::clicked, this, &RenderWindow::findModelsOnline);
    connect(m_openLoras, &QPushButton::clicked, this, &RenderWindow::openLorasFolder);
    connect(m_findLoras, &QPushButton::clicked, this, &RenderWindow::findLorasOnline);

    // The LoRAs: a pick puts the LoRA in the slot at its own weight; the weight is stored when its
    // gesture ends (a value set from outside a gesture is a whole gesture). Choosing runs nothing.
    for (int i = 0; i < kLoraSlots; ++i) {
        LoraSlot& slot = m_loraSlots[static_cast<std::size_t>(i)];
        connect(slot.picker, &MenuPickerButton::currentChanged, this, [this, i](int index) {
            const LoraSlot& s = m_loraSlots[static_cast<std::size_t>(i)];
            if (index >= 0 && index < s.keys.size() && (index == 0 || !s.keys[index].isEmpty())) {
                setLora(i, s.keys[index]);
            }
        });
        // (The folder is looked through again whenever a list is opened, as the Model list's is.)
        connect(slot.picker->pickerMenu(), &QMenu::aboutToShow, this, [this] {
            if (enhanceHelperPresent()) {
                if (EnhanceService* service = EnhanceService::instance()) {
                    service->refresh();
                }
            }
            fillLoraPickers();
        });
        connect(slot.weight, &DragNumberBox::editingStarted, this, [this, i] { m_loraSlots[static_cast<std::size_t>(i)].weightEditing = true; });
        connect(slot.weight, &DragNumberBox::valueChanged, this, [this, i](double) {
            if (!m_loraSlots[static_cast<std::size_t>(i)].weightEditing) {
                storeSettings();
                applyEnhanceSettings();
            }
        });
        connect(slot.weight, &DragNumberBox::editingFinished, this, [this, i] {
            m_loraSlots[static_cast<std::size_t>(i)].weightEditing = false;
            storeSettings();
            applyEnhanceSettings();
        });
        connect(slot.weightRestore, &QToolButton::clicked, this, [this, i] {
            const LoraSlot& s = m_loraSlots[static_cast<std::size_t>(i)];
            EnhanceService* service = enhanceHelperPresent() ? EnhanceService::existing() : nullptr;
            const EnhanceLoraChoice* lora = service != nullptr ? service->lora(s.key) : nullptr;
            s.weight->setValue(lora != nullptr ? lora->weight : 100);
        });
    }

    // The prompt row. The box's text is taken by Render AI (Ctrl+Enter), a pick or Reset: what the
    // box shows is what the pass runs with. Typing runs nothing.
    // (A prompt typed is a setting changed: Render AI comes back to life for it.)
    connect(m_prompt, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_settingPrompt) {
            syncPromptControls();
            syncRenderButton();
        }
    });
    connect(m_negative, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_settingPrompt) {
            syncPromptControls();
            syncRenderButton();
        }
    });
    connect(m_closeups, &QCheckBox::toggled, this, [this](bool) {
        storeSettings();
        applyEnhanceSettings();
    });
    connect(m_resetPrompt, &QPushButton::clicked, this, &RenderWindow::resetPrompt);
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
    connect(m_savePromptAction, &QAction::triggered, this, &RenderWindow::askSavePrompt);
    connect(m_deletePromptAction, &QAction::triggered, this, &RenderWindow::askDeletePrompt);
    connect(m_enhanceBackdrop, &QCheckBox::toggled, this, [this](bool) {
        storeSettings();
        applyEnhanceSettings(); // (no run: what is shown is rebuilt with the backdrop kept, or not)
    });
    // (The status line says which picture is shown while Compare is held.)
    connect(m_compare, &QPushButton::pressed, this, [this] { holdCompare(1); });
    connect(m_compare, &QPushButton::released, this, [this] { holdCompare(0); });
    connect(m_getModel, &QPushButton::clicked, this, [this] { offerEnhanceDownload(); });

    // The tab shown last is the one the window opens on next time.
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int index) {
        PreferencesManager::instance().setValue(Constants::PREF_RENDER_TAB, QString::number(index));
        if (index == static_cast<int>(Tab::Cycles)) {
            ensureDevices(); // (its Device list is the engine's: asked for now, once)
        }
        showStatus(); // (the Render button renders a cartoon from the Cartoon tab, and the status line names its engine)
    });

    connect(&m_session, &RenderSession::imageChanged, this, &RenderWindow::refreshPicture);
    connect(&m_session, &RenderSession::statusChanged, this, &RenderWindow::showStatus);
    connect(&m_session, &RenderSession::ended, this, [this] {
        // A render that ended before its first pixels — it failed while loading, or was stopped
        // there — leaves the picture area showing its hint, which said "Rendering…": it says what
        // happened instead (the status line has the reason).
        if (!m_session.hasImage()) {
            m_view->setHint(m_session.status().state == renderapi::State::Failed ? tr("The render failed.") : idleHint());
        }
        // RENDER AI's Cycles render has ended: the pass runs on it if it finished (the session
        // handed it to the pass before saying so) — from the event loop, not from inside the
        // session's own ending — and is dropped if it failed or was stopped.
        if (m_aiPending) {
            if (m_session.status().state == renderapi::State::Finished && m_stage->hasPicture()) {
                QTimer::singleShot(0, this, [this] {
                    if (!m_aiPending) {
                        return; // (Esc in the moment between: nothing runs)
                    }
                    m_aiPending = false;
                    runEnhancePass();
                    showStatus();
                });
            } else {
                m_aiPending = false;
            }
        }
        showStatus();
    });
}

void RenderWindow::applyEnhanceSettings() {
    EnhanceSettings settings;
    settings.strength = static_cast<int>(m_strength->value());
    settings.seed = m_seedSetting;
    settings.modelKey = m_modelKey;
    settings.prompt = m_promptSetting;
    settings.negativeIsOwn = m_negativeOwn;
    settings.negative = m_negativeSetting;
    settings.keepBackdrop = !m_enhanceBackdrop->isChecked();
    settings.closeups = m_closeups->isChecked();
    settings.loras = loraSettings();
    m_stage->setSettings(settings);
    showStatus();
}

QString RenderWindow::wantedEnhanceDownload() const {
    // (The CHOSEN model as it stands — not what the pass said when it last could not run: that word
    // outlived another model being chosen, or the download itself, and Render AI then opened the
    // download dialog for a model nobody had asked for, at every press until the next render.)
    if (!enhanceHelperPresent()) {
        return QString();
    }
    EnhanceService* service = EnhanceService::instance();
    if (service == nullptr) {
        return QString();
    }
    const EnhanceModelChoice* choice = service->choice(service->pickChoice(m_modelKey));
    return (choice != nullptr && choice->standard && !choice->ready) ? choice->manifestId : QString();
}

void RenderWindow::fillEnhanceModels() {
    EnhanceService* service = EnhanceService::existing();
    if (service == nullptr) {
        return;
    }
    const QVector<EnhanceModelChoice>& choices = service->choices();
    QList<MenuPickerButton::Item> items;
    m_modelKeys.clear();
    for (const EnhanceModelChoice& c : choices) {
        QString label = c.name;
        if (!c.ready) {
            label = c.standard ? tr("%1 (not downloaded)").arg(c.name) : tr("%1 (cannot run)").arg(c.name);
        }
        items.append({label, false, c.note});
        m_modelKeys << c.key;
    }
    // What else the folder holds, greyed — so a file put in it is never simply missing from the
    // list: the files a helper is still reading, the files that are no model the pass runs, and
    // the files at the folder's top, in no model folder (where the user's own went before the
    // folder was laid out as ComfyUI's).
    const int unread = static_cast<int>(service->store().unprobedFiles().size());
    const QVector<EnhanceRefusedFile> refused = service->store().refusedFiles();
    const QStringList stray = service->store().strayFiles();
    if ((unread > 0 || !refused.isEmpty() || !stray.isEmpty()) && !items.isEmpty()) {
        items.last().separatorAfter = true;
    }
    if (unread > 0) {
        items.append({unread == 1 ? tr("Reading 1 new file…") : tr("Reading %1 new files…").arg(unread), false,
                      tr("New files in the models folder are being looked at; the ones that are models appear here."), false});
        m_modelKeys << QString();
    }
    if (!refused.isEmpty()) {
        constexpr int kMostListed = 20;
        QStringList lines;
        for (int i = 0; i < refused.size() && i < kMostListed; ++i) {
            lines << QStringLiteral("%1: %2").arg(QFileInfo(refused[i].path).fileName(), refused[i].reason);
        }
        if (refused.size() > kMostListed) {
            lines << tr("… and %1 more").arg(refused.size() - kMostListed);
        }
        items.append({refused.size() == 1 ? tr("1 other file is no model it can run")
                                          : tr("%1 other files are no model it can run").arg(refused.size()),
                      false, lines.join(QLatin1Char('\n')), false});
        m_modelKeys << QString();
    }
    if (!stray.isEmpty()) {
        constexpr int kMostListed = 20;
        QStringList names;
        for (int i = 0; i < stray.size() && i < kMostListed; ++i) {
            names << QFileInfo(stray[i]).fileName();
        }
        if (stray.size() > kMostListed) {
            names << tr("… and %1 more").arg(stray.size() - kMostListed);
        }
        items.append({stray.size() == 1 ? tr("1 file is in no model folder") : tr("%1 files are in no model folder").arg(stray.size()),
                      false,
                      tr("At the top of the AI models folder, where no model is looked for. Move a model into its "
                         "checkpoints folder (or diffusion_models, for a diffusion model alone) and a LoRA into its loras "
                         "folder:")
                          + QChar(0x0A) + names.join(QChar(0x0A)),
                      false});
        m_modelKeys << QString();
    }
    if (items.isEmpty()) {
        items.append({tr("No model"), false, tr("There is no AI Enhance model description beside the helper."), false});
        m_modelKeys << QString();
    }
    const QString key = service->pickChoice(m_modelKey);
    m_model->setItems(items);
    m_model->setCurrentIndex(qMax(0, static_cast<int>(m_modelKeys.indexOf(key)))); // (silent)
    m_openModels->setToolTip(tr("Open the AI models folder, where the model list's models are: %1\n\nPut a model file of "
                                "your own (.gguf or .safetensors) in its checkpoints folder, or in its diffusion_models folder "
                                "if it is a diffusion model alone, and it is in the list the next time the list is opened.")
                                 .arg(QDir::toNativeSeparators(service->modelsFolder())));
    // (The model's own prompt may have changed with the list: a model downloaded, its settings file read.)
    followDefaultPrompt();
}

bool RenderWindow::offerEnhanceDownload() {
    const QString manifestId = wantedEnhanceDownload();
    if (manifestId.isEmpty() || m_offeringDownload) {
        return false;
    }
    m_offeringDownload = true;
    const bool downloaded = EnhanceDownloadDialog::offer(this, manifestId);
    m_offeringDownload = false;
    fillEnhanceModels();
    showStatus();
    return downloaded;
}

QString RenderWindow::enhanceStatus() const {
    switch (m_stage->state()) {
    case EnhanceStage::State::Idle:
        return QString();
    case EnhanceStage::State::Running:
        if (m_stage->stage() == QLatin1String("loading")) {
            return tr("AI Enhance: loading the model…");
        }
        if (m_stage->closeupCount() > 0) {
            return m_stage->steps() > 0 ? tr("AI Enhance: close-up %1 of %2, step %3 of %4")
                                              .arg(m_stage->closeupIndex())
                                              .arg(m_stage->closeupCount())
                                              .arg(m_stage->step())
                                              .arg(m_stage->steps())
                                        : tr("AI Enhance: close-up %1 of %2").arg(m_stage->closeupIndex()).arg(m_stage->closeupCount());
        }
        if (m_stage->steps() > 0) {
            return tr("AI Enhance: step %1 of %2").arg(m_stage->step()).arg(m_stage->steps());
        }
        return tr("AI Enhance: starting…");
    case EnhanceStage::State::Done:
        if (m_stage->comparing()) {
            return tr("Showing the render without AI Enhance");
        }
    {
        // (Against the own prompt of the model the RESULT was made with: another one chosen since
        // has another, and its result is not "with your prompt" for that.)
        QString text = (m_stage->enhancedPrompt() != defaultPromptOf(m_stage->enhancedModel())
                            ? tr("AI Enhanced in %1 s at Strength %2, seed %3, with your prompt")
                            : tr("AI Enhanced in %1 s at Strength %2, seed %3"))
                           .arg(m_stage->seconds(), 0, 'f', 1)
                           .arg(m_stage->enhancedStrength())
                           .arg(m_stage->enhancedSeed());
        if (m_stage->closeupsMade() == 1) {
            text += tr(", with a close-up");
        } else if (m_stage->closeupsMade() > 1) {
            text += tr(", with %1 close-ups").arg(m_stage->closeupsMade());
        }
        if (m_stage->enhancedLoras().size() == 1) {
            text += tr(", with a LoRA");
        } else if (m_stage->enhancedLoras().size() > 1) {
            text += tr(", with %1 LoRAs").arg(m_stage->enhancedLoras().size());
        }
        if (!m_stage->leftOutLoras().isEmpty()) {
            // (Its first line in the status bar; every one in its tooltip: showStatus.)
            text += QChar(0x0A) + tr("LoRAs left out (made for another model, or not in the loras folder):") + QChar(0x0A)
                  + m_stage->leftOutLoras().join(QChar(0x0A));
        }
        return text;
    }
    case EnhanceStage::State::Failed:
        return tr("AI Enhance failed: %1").arg(m_stage->message());
    case EnhanceStage::State::Stopped:
        return m_stage->showsEnhanced() ? tr("AI Enhance stopped: the picture made so far is shown")
                                        : tr("AI Enhance stopped: the render's own picture is shown");
    case EnhanceStage::State::Unavailable:
        return tr("AI Enhance: %1").arg(m_stage->message());
    }
    return QString();
}

void RenderWindow::refreshPicture() {
    // (Compare held over a Cartoon render: its comparison — the session's image() is the pass's
    // own business for a Cycles render, where the stage shows the render's own picture.)
    const bool comparison = m_comparingCartoon && m_session.cartoon() && !m_session.comparisonImage().isNull();
    m_view->setImage(comparison ? m_session.comparisonImage() : m_session.image(), m_session.options().transparent);
}

void RenderWindow::holdCompare(int held) {
    const bool on = held != 0;
    // Over a Cartoon render its comparison is the window's to show; over a Cycles render the AI
    // Enhance pass shows the render's own picture (the stage's compare). A let-go ends both.
    const bool cartoon = m_session.cartoon() && !m_session.comparisonImage().isNull();
    m_stage->setComparing(on && !m_session.cartoon());
    if (m_comparingCartoon != (on && cartoon)) {
        m_comparingCartoon = on && cartoon;
        refreshPicture();
    }
    showStatus();
}

void RenderWindow::ensureDevices() {
    if (m_devicesBuilt) {
        return;
    }
    m_devicesBuilt = true;
    // (A moment to a few seconds, once: the busy pointer says the window is at work.)
    QApplication::setOverrideCursor(Qt::BusyCursor);
    buildDevices();
    QApplication::restoreOverrideCursor();
}

void RenderWindow::buildDevices() {
    m_engineError.clear();
    RenderSession::engine(&m_engineError); // (kept: why an INSTALLED engine has no device to offer)
    m_devices = RenderSession::devices();
    QList<MenuPickerButton::Item> items;
    for (const RenderDevice& device : m_devices) {
        items.append({device.label(), device.type == renderapi::DeviceType::Cpu && m_devices.size() > 1, QString()});
    }
    if (items.isEmpty()) {
        items.append({tr("No render engine"), false, QString()});
    }
    m_device->setItems(items);

    // The device chosen last, if it is still there; else the best one there is.
    QString wanted = PreferencesManager::instance().getValue(Constants::PREF_RENDER_DEVICE).toString();
    int     index = -1;
    for (int pass = 0; pass < 2 && index < 0; ++pass) {
        for (int i = 0; i < m_devices.size(); ++i) {
            if (m_devices[i].id == wanted) {
                index = i;
                break;
            }
        }
        wanted = RenderSession::defaultDeviceId();
    }
    m_device->setCurrentIndex(qMax(index, 0));
}

void RenderWindow::loadSettings() {
    const PreferencesManager& prefs = PreferencesManager::instance();
    bool                      ok = false;
    const int size = prefs.getValue(Constants::PREF_RENDER_SIZE).toString().toInt(&ok);
    m_size->setCurrentIndex(ok ? qBound(0, size, kSizeCount - 1) : 0);
    const int samples = prefs.getValue(Constants::PREF_RENDER_SAMPLES).toString().toInt(&ok);
    m_samples->setValue(ok ? qBound(1, samples, 4096) : kDefaultSamples);
    m_denoise->setChecked(prefs.getValue(Constants::PREF_RENDER_DENOISE, QStringLiteral("1")).toString() != QStringLiteral("0"));
    m_transparent->setChecked(prefs.getValue(Constants::PREF_RENDER_TRANSPARENT).toString() == QStringLiteral("1"));
    const int strength = prefs.getValue(Constants::PREF_RENDER_ENHANCE_STRENGTH).toString().toInt(&ok);
    m_strength->setValue(ok ? qBound(0, strength, 100) : 50);
    {
        bool         seedOk = false;
        const qint64 seed = prefs.getValue(Constants::PREF_RENDER_ENHANCE_SEED).toString().toLongLong(&seedOk);
        m_seedSetting = seedOk ? std::clamp(seed, qint64(0), kMostEnhanceSeed) : kDefaultEnhanceSeed;
        m_seed->setText(QString::number(m_seedSetting));
    }
    m_modelKey = prefs.getValue(Constants::PREF_RENDER_ENHANCE_MODEL).toString();
    m_promptSetting = prefs.getValue(Constants::PREF_RENDER_ENHANCE_PROMPT).toString().trimmed();
    m_negativeOwn = prefs.getValue(Constants::PREF_RENDER_ENHANCE_NEGATIVE_OWN, QStringLiteral("1")).toString() != QLatin1String("0");
    m_negativeSetting = m_negativeOwn ? QString() : prefs.getValue(Constants::PREF_RENDER_ENHANCE_NEGATIVE).toString().trimmed();
    m_closeups->setChecked(prefs.getValue(Constants::PREF_RENDER_ENHANCE_CLOSEUPS, QStringLiteral("1")).toString() != QLatin1String("0"));
    // (Absent: the backdrop kept — the default, chosen on test renders: docs/manual/rendering.md.)
    m_enhanceBackdrop->setChecked(prefs.getValue(Constants::PREF_RENDER_ENHANCE_BACKDROP).toString() == QLatin1String("enhance"));
    {
        QVector<QPair<QString, int>> loras;
        const QJsonArray stored =
            QJsonDocument::fromJson(prefs.getValue(Constants::PREF_RENDER_ENHANCE_LORAS).toString().toUtf8()).array();
        for (const QJsonValue& value : stored) {
            const QJsonObject o = value.toObject();
            loras.push_back({o.value(QStringLiteral("path")).toString(), o.value(QStringLiteral("weight")).toInt(100)});
        }
        applyLoraSettings(loras);
    }
    // (The device chosen last is put into its picker when the engine's list is: buildDevices.)
    // The tab shown last (the Cartoon tab once it is handed over: setCartoonPanel).
    const int tab = prefs.getValue(Constants::PREF_RENDER_TAB).toString().toInt(&ok);
    if (ok && tab >= 0 && tab < m_tabs->count()) {
        m_tabs->setCurrentIndex(tab);
    }
}

void RenderWindow::storeSettings() {
    // ONLY WHAT CHANGED IS WRITTEN: this is called at every change of any control, at every render
    // and — through the prompt boxes — up to three times at a Render AI, and each value written is a
    // transaction of the preferences database (twelve of them a call, as it was).
    PreferencesManager& prefs = PreferencesManager::instance();
    const auto put = [&prefs](const QString& key, const QString& value) {
        if (prefs.getValue(key).toString() != value) {
            prefs.setValue(key, value);
        }
    };
    put(Constants::PREF_RENDER_SIZE, QString::number(qMax(m_size->currentIndex(), 0)));
    put(Constants::PREF_RENDER_SAMPLES, QString::number(static_cast<int>(m_samples->value())));
    put(Constants::PREF_RENDER_DENOISE, m_denoise->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
    put(Constants::PREF_RENDER_TRANSPARENT, m_transparent->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
    put(Constants::PREF_RENDER_ENHANCE_STRENGTH, QString::number(static_cast<int>(m_strength->value())));
    put(Constants::PREF_RENDER_ENHANCE_SEED, QString::number(m_seedSetting));
    if (!m_modelKey.isEmpty()) {
        put(Constants::PREF_RENDER_ENHANCE_MODEL, m_modelKey);
    }
    put(Constants::PREF_RENDER_ENHANCE_BACKDROP,
                   m_enhanceBackdrop->isChecked() ? QStringLiteral("enhance") : QStringLiteral("keep"));
    put(Constants::PREF_RENDER_ENHANCE_PROMPT, m_promptSetting);
    put(Constants::PREF_RENDER_ENHANCE_NEGATIVE_OWN, m_negativeOwn ? QStringLiteral("1") : QStringLiteral("0"));
    put(Constants::PREF_RENDER_ENHANCE_NEGATIVE, m_negativeSetting);
    put(Constants::PREF_RENDER_ENHANCE_CLOSEUPS, m_closeups->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
    {
        QJsonArray loras;
        for (const QPair<QString, int>& slot : loraSettings()) {
            loras.append(QJsonObject{{QStringLiteral("path"), slot.first}, {QStringLiteral("weight"), slot.second}});
        }
        put(Constants::PREF_RENDER_ENHANCE_LORAS, QString::fromUtf8(QJsonDocument(loras).toJson(QJsonDocument::Compact)));
    }
    const int device = m_device->currentIndex();
    if (device >= 0 && device < m_devices.size()) {
        put(Constants::PREF_RENDER_DEVICE, m_devices[device].id);
    }
}

QSize RenderWindow::renderSize(const RenderSceneHolder::View& view) const {
    const SizePreset& preset = kSizes[qBound(0, m_size->currentIndex(), kSizeCount - 1)];
    if (preset.width > 0) {
        return QSize(preset.width, preset.height);
    }
    // The viewport's own pixels (even numbers: every image format and encoder is happy with them).
    return QSize(qMax(16, view.width & ~1), qMax(16, view.height & ~1));
}

void RenderWindow::startCartoonRender() {
    if (!m_cartoonSource) {
        QMessageBox::information(this, tr("Render"), tr("The viewport is not ready to be rendered yet."));
        return;
    }
    RenderSceneHolder::View view;
    const QSize             viewport = m_viewportSize ? m_viewportSize() : QSize();
    view.width = viewport.width();
    view.height = viewport.height();
    const QSize size = renderSize(view);
    storeSettings();
    m_skippedSplats = 0;

    // A render still running is the one being replaced: it ends FIRST (as a Cycles render ends
    // the one before it), so that it does not hold the graphics card through the drawing below.
    m_session.stop();

    // The picture is made in one go by the viewport's renderer (a moment, a few seconds at the
    // largest sizes): the busy pointer says so, and the window's own controls take no click
    // meanwhile.
    m_view->setImage(QImage());
    m_view->setHint(tr("Rendering…"));
    m_view->repaint();
    QApplication::setOverrideCursor(Qt::BusyCursor);
    CartoonPicture picture;
    QString        error;
    bool           made = m_cartoonSource(size.width(), size.height(), m_transparent->isChecked(), picture, &error);
    QApplication::restoreOverrideCursor();
    if (made && !m_session.showPicture(std::move(picture))) {
        made = false;
        error = tr("The renderer returned no picture.");
    }
    if (made) {
        // (Read after the drawing: the cartoon maps it may have made are no change of the scene.)
        m_cartoonKeyOfPicture = cartoonKey();
    }
    if (!made) {
        // The session holds what it held — an earlier render's picture, or none — and that is
        // what Save Image saves: the view shows it again, under its own status line.
        refreshPicture();
        m_view->setHint(tr("The render could not be made."));
        QMessageBox::warning(this, tr("Render"), tr("The Cartoon render could not be made.\n\n%1").arg(error));
    }
    showStatus();
}

RenderWindow::Engine RenderWindow::renderEngine() const {
    const int tab = m_tabs != nullptr ? m_tabs->currentIndex() : static_cast<int>(Tab::Cycles);
    // (The Cartoon tab's Render renders its settings; Render AI's pass is for a Cycles render.)
    return tab == static_cast<int>(Tab::Cartoon) ? Engine::Cartoon : Engine::Cycles;
}

bool RenderWindow::busy() const {
    return m_session.running() || m_stage->running() || m_aiPending;
}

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

void RenderWindow::startRender() {
    if (busy() || renderShown()) {
        return; // (the button is greyed meanwhile; F12 and Ctrl+Enter here do nothing either)
    }
    const int tab = m_tabs != nullptr ? m_tabs->currentIndex() : static_cast<int>(Tab::Cycles);
    if (tab == static_cast<int>(Tab::Enhance)) {
        startAiRender();
    } else if (renderEngine() == Engine::Cartoon) {
        startCartoonRender();
    } else {
        startCyclesRender();
    }
}

void RenderWindow::startAiRender() {
    if (!enhanceHelperPresent()) {
        return;
    }
    takeSeedText();  // (what the boxes hold is what the pass runs with)
    takeBoxPrompt();
    // The model first: a standard model that is not on this computer is offered for download, and
    // Render AI goes on once it is here.
    if (!wantedEnhanceDownload().isEmpty() && !offerEnhanceDownload()) {
        showStatus();
        return;
    }
    // A finished Cycles render shown (the pass holds it) of the scene as it is, with the Render
    // tab's settings as they are: the pass runs on it.
    if (m_stage->hasPicture() && !m_session.cartoon() && m_cyclesKeyOfRender == cyclesKey()) {
        runEnhancePass();
        showStatus();
        return;
    }
    // None shown — nothing yet, a Cartoon picture, a render that was stopped, a render of the
    // scene as it was before a change: one is made first, with the Cycles tab's settings, and the
    // pass runs once it has finished (connectControls).
    m_aiPending = true;
    if (!startCyclesRender()) {
        m_aiPending = false;
    }
    showStatus();
}

void RenderWindow::runEnhancePass() {
    takeSeedText();  // (what the boxes hold now: they may have been typed in while the render ran)
    takeBoxPrompt();
    m_enhanceKeyOfRun = enhanceKey();
    m_stage->run();
}

bool RenderWindow::startCyclesRender() {
    ensureDevices(); // (the engine loaded, its devices listed, the stored one chosen: at the latest here)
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
        const BusyPointer busy;
        scene = m_source ? m_source() : nullptr;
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
    // capture and here), with the settings below.
    const QString key = cyclesKey();

    RenderOptions     options;
    const QSize       size = renderSize(scene->view());
    const int         device = m_device->currentIndex();
    options.width = size.width();
    options.height = size.height();
    options.samples = static_cast<int>(m_samples->value());
    options.deviceId = (device >= 0 && device < m_devices.size() && m_devices[device].type != renderapi::DeviceType::Cpu)
                           ? m_devices[device].id
                           : QString();
    options.denoise = m_denoise->isChecked();
    options.transparent = m_transparent->isChecked();
    storeSettings();

    const QString rendering = tr("Rendering…");
    m_view->setImage(QImage());
    m_view->setHint(rendering);
    m_view->repaint();
    bool started = false;
    {
        // (Starting ends a render this one replaces — which waits for the engine's thread — and
        // draws a splat scene's layers at the render's size: still this thread's work.)
        const BusyPointer busy;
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

bool RenderWindow::stopRender() {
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
    const BusyPointer busy;
    m_session.stop(); // (statusChanged then puts the outcome in the status line)
    return true;
}

void RenderWindow::saveImage() {
    if (!m_session.hasImage()) {
        return;
    }
    PreferencesManager& prefs = PreferencesManager::instance();
    const QString start = prefs.rememberedDirectory(Constants::PREF_LAST_RENDER_DIR,
                                                    QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));
    // The kinds of file, in the dialog's order: the filter's text and the extension a name
    // typed WITHOUT one is given when that filter is the one chosen.
    const QString     filters[] = {tr("PNG image (*.png)"), tr("JPEG image (*.jpg *.jpeg)"), tr("OpenEXR image, linear (*.exr)")};
    const char* const suffixes[] = {".png", ".jpg", ".exr"};
    QString           filter;
    QString           path = QFileDialog::getSaveFileName(this, tr("Save Image"), QDir(start).filePath(tr("render.png")),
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
        for (int i = 0; i < 3; ++i) {
            if (filter == filters[i]) {
                kind = i;
            }
        }
        path += QLatin1String(suffixes[kind]);
    }
    prefs.setValue(Constants::PREF_LAST_RENDER_DIR, QFileInfo(path).absolutePath());
    QString error;
    bool    saved = false;
    {
        const BusyPointer busy; // (a large OpenEXR file is over a hundred megabytes to encode)
        saved = m_session.save(path, &error);
    }
    if (!saved) {
        QMessageBox::warning(this, tr("Save Image"), tr("The image could not be saved.\n\n%1").arg(error));
    }
}

QString RenderWindow::cyclesKey() const {
    const int     device = m_device->currentIndex();
    const QString deviceId = (device >= 0 && device < m_devices.size()) ? m_devices[device].id : QString();
    return QStringList{QStringLiteral("cycles"), QString::number(m_stamp ? m_stamp(false) : 0),
                       QString::number(m_size->currentIndex()), QString::number(m_transparent->isChecked() ? 1 : 0),
                       QString::number(static_cast<int>(m_samples->value())), deviceId,
                       QString::number(m_denoise->isChecked() ? 1 : 0)}
        .join(QLatin1Char('|'));
}

QString RenderWindow::cartoonKey() const {
    return QStringList{QStringLiteral("cartoon"), QString::number(m_stamp ? m_stamp(true) : 0),
                       QString::number(m_size->currentIndex()), QString::number(m_transparent->isChecked() ? 1 : 0)}
        .join(QLatin1Char('|'));
}

QString RenderWindow::enhanceKey() const {
    return QStringList{QStringLiteral("enhance"), QString::number(static_cast<int>(m_strength->value())),
                       QString::number(seedInBox()), m_modelKey,
                       QString::number(m_closeups->isChecked() ? 1 : 0),
                       QString::number(m_enhanceBackdrop->isChecked() ? 1 : 0), m_prompt->toPlainText().trimmed(),
                       m_negative->toPlainText().trimmed(), loraKeyText()}
        .join(QChar(0x1f)); // (a separator no prompt holds)
}

bool RenderWindow::renderShown() const {
    if (busy() || !m_session.hasImage() || m_session.status().state != renderapi::State::Finished) {
        return false; // (nothing finished is shown: a render running, stopped or failed, or none)
    }
    const int tab = m_tabs != nullptr ? m_tabs->currentIndex() : static_cast<int>(Tab::Cycles);
    if (tab == static_cast<int>(Tab::Enhance)) {
        // Render AI: the Cycles render shown is of the scene and settings as they are, and the
        // pass's picture shown was made with the AI Enhance tab's settings as they are.
        return !m_session.cartoon() && m_cyclesKeyOfRender == cyclesKey() &&
               m_stage->state() == EnhanceStage::State::Done && m_stage->showsEnhanced() &&
               m_enhanceKeyOfRun == enhanceKey();
    }
    if (renderEngine() == Engine::Cartoon) {
        return m_session.cartoon() && m_cartoonKeyOfPicture == cartoonKey();
    }
    // (A Cycles render the AI Enhance pass was run on is still that render: the Cycles tab's
    // Render would make it again. Compare shows it as it was.)
    return !m_session.cartoon() && m_cyclesKeyOfRender == cyclesKey();
}

void RenderWindow::syncRenderButton() {
    if (m_render == nullptr) {
        return;
    }
    const bool helper = enhanceHelperPresent();
    // THE RENDER BUTTON FOLLOWS THE TAB IN FRONT, and is greyed while anything renders (Esc stops
    // it) and while what it would make is shown. For Cycles it is live while an engine is
    // INSTALLED — also one that would not load, or has not been asked yet: pressing Render says
    // why it cannot. The Cartoon renderer needs none. Where it cannot render, its tooltip says why.
    const int  tab = m_tabs != nullptr ? m_tabs->currentIndex() : static_cast<int>(Tab::Cycles);
    const bool idle = !busy();
    bool       available = true;
    QString    tip;
    if (tab == static_cast<int>(Tab::Cartoon)) {
        m_render->setText(tr("Render Cartoon"));
        tip = tr("Render the scene as a cartoon picture, with this tab's settings and the Cycles tab's size (F12).");
    } else if (tab == static_cast<int>(Tab::Enhance)) {
        m_render->setText(tr("Render AI"));
        available = helper && m_engineInstalled;
        tip = !helper            ? tr("This copy of PoseStudio was built without the AI Enhance engine.")
              : !m_engineInstalled ? tr("AI Enhance works on a Cycles render, and this copy has no Cycles render engine.")
                                   : tr("Run the AI Enhance pass with this tab's settings on the Cycles render shown — or, "
                                        "when the picture shown is none, or the scene has changed since it was rendered, "
                                        "make one first with the Cycles tab's settings (F12, or Ctrl+Enter in a prompt "
                                        "box). Esc stops it.");
    } else {
        m_render->setText(tr("Render"));
        available = m_engineInstalled;
        tip = m_engineInstalled ? tr("Render the scene as the viewport shows it now, with this tab's settings (F12). Esc "
                                     "stops a running render.")
                                : tr("This copy of PoseStudio has no Cycles render engine. The Cartoon tab renders without "
                                     "one.");
    }
    const bool shown = idle && available && renderShown();
    m_render->setEnabled(idle && available && !shown);
    m_render->setToolTip(shown ? tr("Rendered: the picture shown is the scene as it is, with these settings. Change the "
                                    "scene or a setting, or go to another tab, to render again.")
                               : tip);
}

void RenderWindow::syncControls() {
    const bool running = m_session.running();
    const bool cartoon = renderEngine() == Engine::Cartoon;
    const bool cycles = !m_devices.isEmpty();
    const bool helper = enhanceHelperPresent();
    syncRenderButton();
    m_save->setEnabled(m_session.hasImage());
    // The Device list is the engine's: greyed until the engine has been asked and offered one.
    m_device->setEnabled(cycles);
    m_deviceLabel->setEnabled(cycles);
    // THE AI ENHANCE TAB is always live — nothing on it runs the pass: Render AI does — but in a
    // copy without the AI Enhance engine (Render AI's tooltip says why).
    m_strengthCaption->setEnabled(helper);
    m_strength->setEnabled(helper);
    m_strengthRestore->setEnabled(helper);
    m_seedCaption->setEnabled(helper);
    m_seed->setEnabled(helper);
    m_seedRandom->setEnabled(helper);
    m_seedRestore->setEnabled(helper);
    m_modelCaption->setEnabled(helper);
    m_model->setEnabled(helper);
    m_enhanceBackdrop->setEnabled(helper);
    // COMPARE: over a Cartoon render with its comparison, the same view in PBR Shaded; over a
    // Cycles render the AI Enhance pass has a result for, the render before the pass.
    const bool compareCartoon = !running && m_session.cartoon() && !m_session.comparisonImage().isNull();
    const bool compareEnhanced = !m_session.cartoon() && !m_stage->enhanced().isNull();
    m_compare->setEnabled(compareCartoon || compareEnhanced);
    m_compare->setToolTip(compareCartoon ? tr("Hold to see the same view as the viewport's PBR Shaded mode draws it, "
                                              "the photoreal picture of what was cartooned")
                                         : tr("Hold to see the render as it was before the AI Enhance pass"));
    if (m_comparingCartoon && !compareCartoon) {
        m_comparingCartoon = false; // (the picture it compared is gone: a render started, or another shown)
        refreshPicture();
    }
    m_modelForm->setRowVisible(m_getModelRow, helper && !wantedEnhanceDownload().isEmpty());
    m_openModels->setEnabled(helper);
    m_findModels->setEnabled(helper);
    m_openLoras->setEnabled(helper);
    {
        // (The LoRAs the chosen model's maker means are another model's when another is chosen:
        // the link follows the Model list, and is greyed for a kind of model Civitai has no LoRAs
        // of that the pass can use.)
        QStringList bases;
        const bool loraPage = helper && !lorasPageForModel(&bases).isEmpty();
        m_findLoras->setEnabled(loraPage);
        m_findLoras->setToolTip(
            loraPage ? tr("Opens civitai.com in your web browser, on the LoRAs made for the model chosen above "
                          "(Civitai's %1), the most downloaded first. Download one into the loras folder (Open "
                          "LoRAs Folder) and choose it in a LoRA slot.\n\nCivitai is another company's site, and "
                          "every LoRA there has a license of its own: read it before you use the LoRA.")
                           .arg(bases.join(QStringLiteral(", ")))
                     : tr("Civitai has no LoRAs AI Enhance can use for the kind of model chosen above."));
    }
    m_promptCaption->setEnabled(helper);
    m_promptPicker->setEnabled(helper);
    m_prompt->setEnabled(helper);
    const bool closeups = helper && modelMakesCloseups();
    m_closeups->setEnabled(closeups);
    m_closeups->setToolTip(closeups || !helper
                               ? tr("After the whole picture, each hand and foot in view is enlarged and given a pass of its "
                                    "own, which adds knuckles, skin creases and nails, and laid back in over that hand's or "
                                    "foot's own skin. About a second a part. A hand or foot that fills much of the picture "
                                    "needs none.")
                               : tr("The chosen model makes no close-ups (a model of your own can be given them in the .json "
                                    "file beside it: see the manual)."));
    const bool negative = helper && negativeTakesEffect();
    m_negativeCaption->setEnabled(negative);
    m_negative->setEnabled(negative);
    m_negative->setToolTip(!helper || negative
                               ? tr("What the picture should not have: for example \"blemishes, spots, wrinkles\", which "
                                    "keeps the marks the pass can add off a face. With a negative prompt the pass takes "
                                    "about twice as long. Render AI (Ctrl+Enter) runs the pass with it.")
                               : tr("The chosen model runs without guidance, so a negative prompt has no effect on it."));
    m_negativeCaption->setToolTip(m_negative->toolTip());
    syncPromptControls(); // (Reset: by the box, and by the row's own state just set)
    syncLoraControls();
    // The engine named at the right of the status line is the engine of WHAT IS SHOWN — the render
    // running, else the picture in the window — and the tab's only while there is neither (the
    // Cartoon tab brought forward over a Cycles picture must not relabel that picture).
    const bool showsCycles = running || (m_session.hasImage() && !m_session.cartoon());
    const bool showsCartoon = !running && m_session.hasImage() && m_session.cartoon();
    // (engineName() ASKS the engine, which loads it: not before the list has been built.)
    m_engineText->setText((showsCartoon || (!showsCycles && cartoon)) ? tr("PoseStudio Cartoon")
                          : (m_devicesBuilt || showsCycles)           ? RenderSession::engineName()
                                                                      : tr("Cycles"));
}

void RenderWindow::showStatus() {
    const renderapi::Status& status = m_session.status();
    QString                  text;
    switch (status.state) {
    case renderapi::State::Idle:
        if (renderEngine() != Engine::Cycles || !m_devices.isEmpty() || (m_engineInstalled && !m_devicesBuilt)) {
            text = tr("Ready");
        } else if (m_engineInstalled) {
            // (Installed, asked, and no device: the library would not load — a file missing beside
            // it, an engine built for another version of the application. The loader's own words.)
            text = tr("The Cycles render engine could not be loaded: %1").arg(m_engineError);
        } else {
            text = tr("The Cycles render engine is not installed.");
        }
        break;
    case renderapi::State::Starting:
    case renderapi::State::Rendering: {
        text = QString::fromUtf8(status.text);
        if (status.seconds > 0.5) {
            text += QStringLiteral("   ·   %1").arg(minutesSeconds(status.seconds));
        }
        break;
    }
    case renderapi::State::Finished:
        if (m_session.cartoon()) {
            text = tr("Cartoon render   ·   %1 × %2   ·   %3 s")
                       .arg(m_session.options().width)
                       .arg(m_session.options().height)
                       .arg(status.seconds, 0, 'f', 1);
            if (m_comparingCartoon) {
                text += QStringLiteral("   ·   ") + tr("Compare: the same view in PBR Shaded");
            }
            break;
        }
        text = tr("Finished in %1   ·   %2 × %3   ·   %4 samples")
                   .arg(minutesSeconds(status.seconds))
                   .arg(m_session.options().width)
                   .arg(m_session.options().height)
                   .arg(m_session.options().samples);
        break;
    case renderapi::State::Cancelled:
        text = tr("Stopped at sample %1 of %2").arg(status.sample).arg(status.samples);
        break;
    case renderapi::State::Failed:
        text = tr("The render failed: %1").arg(QString::fromUtf8(status.error));
        break;
    }
    if (m_skippedSplats > 0 && status.state != renderapi::State::Idle && !m_session.compositesSplats()) {
        // (The capture's layers could not be drawn at this size — the graphics card ran out of
        // room, most likely: the render went without it.)
        text += QStringLiteral("   ·   ") + tr("The Gaussian splat scene could not be drawn at this size and was left out");
    }
    // The AI Enhance pass's own line, after the render's (and its progress while it runs).
    const QString enhanced = enhanceStatus();
    if (!enhanced.isEmpty() && !m_session.cartoon()) {
        text += QStringLiteral("   ·   ") + enhanced;
    }
    // ONE LINE: a pass whose helper died says so with the helper's last log lines under its message
    // (LocalEnhanceBackend), and shown whole they made the status bar eight lines tall and the
    // window as wide as the longest of them. The first line is shown; all of it is the tooltip.
    const qsizetype lineEnd = text.indexOf(QLatin1Char('\n'));
    m_statusText->setText(lineEnd < 0 ? text : text.left(lineEnd).trimmed() + QStringLiteral(" …"));
    m_statusText->setToolTip(lineEnd < 0 ? QString() : text);
    if (m_stage->running()) {
        const int steps = m_stage->steps();
        m_progress->setRange(0, steps > 0 ? steps : 0); // (0, 0: busy, steps unknown)
        m_progress->setValue(steps > 0 ? m_stage->step() : 0);
        m_progress->setVisible(true);
    } else {
        m_progress->setRange(0, 1000);
        m_progress->setValue(static_cast<int>(status.progress * 1000.0f + 0.5f));
        m_progress->setVisible(status.state == renderapi::State::Starting || status.state == renderapi::State::Rendering);
    }
    syncControls(); // (Save and the Render button's caption follow the session too)
}

void RenderWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    m_stampPoll->start();
    syncRenderButton();
}

void RenderWindow::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    m_stampPoll->stop();
}

void RenderWindow::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        // Esc stops what is running — a Cycles render, else the AI Enhance pass — and closes the
        // window when nothing is.
        if (!stopRender()) {
            close();
        }
        return;
    }
    if (event->matches(QKeySequence::Save)) {
        saveImage();
        return;
    }
    if (event->key() == Qt::Key_F12 && event->modifiers() == Qt::NoModifier) {
        // The key the window's own button and idle hint name. Render → Render Image's shortcut is
        // the MAIN window's (a window shortcut is matched only while its own window is active),
        // so with this window in front the key arrives here and nowhere else.
        startRender();
        return;
    }
    QWidget::keyPressEvent(event);
}

bool RenderWindow::eventFilter(QObject* watched, QEvent* event) {
    if ((watched == m_prompt || watched == m_negative) && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && (key->modifiers() & Qt::ControlModifier)) {
            startRender(); // (the box is on the AI Enhance tab: Render AI)
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

// ---- the prompt row ------------------------------------------------------------------------

QString RenderWindow::defaultPrompt() const {
    return defaultPromptOf(m_modelKey);
}

QString RenderWindow::defaultPromptOf(const QString& modelKey) const {
    if (!enhanceHelperPresent()) {
        return QString();
    }
    EnhanceService* service = EnhanceService::instance();
    if (service == nullptr) {
        return QString();
    }
    const EnhanceModelChoice* choice = service->choice(service->pickChoice(modelKey));
    return choice != nullptr ? choice->recipe.prompt.trimmed() : QString();
}

QString RenderWindow::defaultNegative() const {
    if (!enhanceHelperPresent()) {
        return QString();
    }
    EnhanceService* service = EnhanceService::instance();
    if (service == nullptr) {
        return QString();
    }
    const EnhanceModelChoice* choice = service->choice(service->pickChoice(m_modelKey));
    return choice != nullptr ? choice->recipe.negative.trimmed() : QString();
}

bool RenderWindow::negativeTakesEffect() const {
    EnhanceService* service = enhanceHelperPresent() ? EnhanceService::instance() : nullptr;
    const EnhanceModelChoice* choice = service != nullptr ? service->choice(service->pickChoice(m_modelKey)) : nullptr;
    return choice != nullptr && choice->recipe.negativeTakesEffect();
}

qint64 RenderWindow::seedInBox() const {
    bool         ok = false;
    const qint64 typed = m_seed->text().trimmed().toLongLong(&ok);
    return ok ? std::clamp(typed, qint64(0), kMostEnhanceSeed) : m_seedSetting;
}

void RenderWindow::takeSeedText() {
    setSeed(seedInBox());
}

void RenderWindow::setSeed(qint64 seed) {
    m_seedSetting = std::clamp(seed, qint64(0), kMostEnhanceSeed);
    const QString shown = QString::number(m_seedSetting);
    if (m_seed->text() != shown) {
        m_seed->setText(shown); // (the number taken, as it is: "007" is 7, past the range its end)
    }
    storeSettings();
    applyEnhanceSettings(); // (nothing runs: Render AI does; the Render button looks again)
}

bool RenderWindow::modelMakesCloseups() const {
    EnhanceService* service = enhanceHelperPresent() ? EnhanceService::instance() : nullptr;
    const EnhanceModelChoice* choice = service != nullptr ? service->choice(service->pickChoice(m_modelKey)) : nullptr;
    return choice != nullptr && choice->recipe.hasCloseups();
}

void RenderWindow::setNegativeText(const QString& text) {
    m_settingPrompt = true;
    m_negative->setPlainText(text);
    m_settingPrompt = false;
    syncPromptControls();
}

bool RenderWindow::promptsAtDefault() const {
    const QString box = m_prompt->toPlainText().trimmed();
    return (box.isEmpty() || box == defaultPrompt()) && m_negative->toPlainText().trimmed() == defaultNegative();
}

QString RenderWindow::boxPromptSetting() const {
    const QString text = m_prompt->toPlainText().trimmed();
    return text == defaultPrompt() ? QString() : text;
}

void RenderWindow::setPromptText(const QString& text) {
    m_settingPrompt = true;
    m_prompt->setPlainText(text);
    m_settingPrompt = false;
    syncPromptControls();
}

void RenderWindow::followDefaultPrompt() {
    // (Each model has its own prompts — an editing model is given an instruction, a model that
    // redraws from noise a description of the picture — so boxes showing the model's own follow
    // the model; a prompt of the user's own stays as it is.)
    const QString ownNegative = defaultNegative();
    const QString negativeBox = m_negative->toPlainText().trimmed();
    if (m_negativeOwn && (negativeBox.isEmpty() || negativeBox == m_negativeDefaultShown.trimmed())) {
        m_negativeDefaultShown = ownNegative;
        setNegativeText(ownNegative);
    }
    m_negativeDefaultShown = ownNegative;
    const QString own = defaultPrompt();
    const QString box = m_prompt->toPlainText().trimmed();
    if (m_promptSetting.isEmpty() && (box.isEmpty() || box == m_promptDefaultShown.trimmed())) {
        m_promptDefaultShown = own;
        setPromptText(own);
        return;
    }
    m_promptDefaultShown = own;
    syncPromptControls();
}

int RenderWindow::savedPromptInBox() const {
    const QString box = m_prompt->toPlainText().trimmed();
    const QString negative = m_negative->toPlainText().trimmed();
    // (Two saved prompts may hold the same text — one saved again under another name: the one that
    // was picked, or saved last, is the one in the box, and the first by name only otherwise.)
    int first = -1;
    for (int i = 0; i < m_savedPrompts.size(); ++i) {
        if (m_savedPrompts[i].prompt == box && (!m_savedPrompts[i].hasNegative || m_savedPrompts[i].negative == negative)) {
            if (m_savedPrompts[i].name == m_pickedPrompt) {
                return i;
            }
            first = first < 0 ? i : first;
        }
    }
    return first;
}

void RenderWindow::fillPromptPicker() {
    QList<MenuPickerButton::Item> items;
    items.append({tr("Model's Own"), !m_savedPrompts.isEmpty(),
                  tr("The chosen model's own prompt and negative prompt: each model has its own")});
    for (const SavedPrompt& saved : std::as_const(m_savedPrompts)) {
        const QString shown = saved.prompt.size() > 300 ? saved.prompt.left(300) + QStringLiteral("…") : saved.prompt;
        items.append({saved.name, false, shown});
    }
    m_promptPicker->setItems(items);
    syncPromptControls();
}

void RenderWindow::syncPromptControls() {
    if (m_prompt == nullptr || m_promptPicker == nullptr) {
        return;
    }
    if (m_negative == nullptr) {
        return;
    }
    const QString box = m_prompt->toPlainText().trimmed();
    const bool    atDefault = promptsAtDefault();
    const int     saved = savedPromptInBox();
    // The picker's caption says what is in the boxes: the model's own, a saved prompt, or neither.
    if (atDefault) {
        m_promptPicker->setCurrentIndex(0);
    } else if (saved >= 0) {
        m_promptPicker->setCurrentIndex(saved + 1);
    } else {
        m_promptPicker->setDetachedCaption(tr("Edited"));
    }
    const bool on = m_prompt->isEnabled();
    m_resetPrompt->setEnabled(on && !atDefault);
    m_savePromptAction->setEnabled(!box.isEmpty());
    m_deletePromptAction->setEnabled(saved >= 0);
}

void RenderWindow::takeBoxPrompt() {
    m_promptSetting = boxPromptSetting();
    if (m_promptSetting.isEmpty()) {
        setPromptText(defaultPrompt()); // (an emptied box is the model's own)
    }
    // (The negative box: the model's own while it holds it; anything else — empty included, which
    // is no negative prompt — is the user's.)
    const QString negative = m_negative->toPlainText().trimmed();
    m_negativeOwn = negative == defaultNegative();
    m_negativeSetting = m_negativeOwn ? QString() : negative;
    storeSettings();
    applyEnhanceSettings();
    syncPromptControls();
}

void RenderWindow::resetPrompt() {
    setPromptText(defaultPrompt());
    setNegativeText(defaultNegative());
    takeBoxPrompt();
}

void RenderWindow::loadSavedPrompts() {
    m_savedPrompts.clear();
    const QByteArray json =
        PreferencesManager::instance().getValue(Constants::PREF_RENDER_ENHANCE_SAVED_PROMPTS).toString().toUtf8();
    const QJsonArray array = QJsonDocument::fromJson(json).array();
    for (const QJsonValue& value : array) {
        const QJsonObject o = value.toObject();
        const QString name = o.value(QStringLiteral("name")).toString().trimmed();
        const QString prompt = o.value(QStringLiteral("prompt")).toString().trimmed();
        if (!name.isEmpty() && !prompt.isEmpty()) {
            const QJsonValue negative = o.value(QStringLiteral("negative"));
            SavedPrompt saved{name, prompt, negative.toString().trimmed(), negative.isString()};
            const QJsonValue loras = o.value(QStringLiteral("loras"));
            if (loras.isArray()) {
                saved.hasLoras = true;
                for (const QJsonValue& slot : loras.toArray()) {
                    const QJsonObject l = slot.toObject();
                    saved.loras.push_back({l.value(QStringLiteral("path")).toString(), l.value(QStringLiteral("weight")).toInt(100)});
                }
            }
            m_savedPrompts.push_back(saved);
        }
    }
    std::sort(m_savedPrompts.begin(), m_savedPrompts.end(), [](const SavedPrompt& a, const SavedPrompt& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
}

void RenderWindow::storeSavedPrompts() {
    QJsonArray array;
    for (const SavedPrompt& saved : std::as_const(m_savedPrompts)) {
        QJsonObject o;
        o.insert(QStringLiteral("name"), saved.name);
        o.insert(QStringLiteral("prompt"), saved.prompt);
        if (saved.hasNegative) {
            o.insert(QStringLiteral("negative"), saved.negative);
        }
        if (saved.hasLoras) {
            QJsonArray loras;
            for (const QPair<QString, int>& slot : saved.loras) {
                loras.append(QJsonObject{{QStringLiteral("path"), slot.first}, {QStringLiteral("weight"), slot.second}});
            }
            o.insert(QStringLiteral("loras"), loras);
        }
        array.append(o);
    }
    PreferencesManager::instance().setValue(Constants::PREF_RENDER_ENHANCE_SAVED_PROMPTS,
                                            QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
}

void RenderWindow::askSavePrompt() {
    const int current = savedPromptInBox();
    bool      ok = false;
    const QString name = QInputDialog::getText(this, tr("Save Prompt"), tr("Save the prompt as:"), QLineEdit::Normal,
                                               current >= 0 ? m_savedPrompts[current].name : QString(), &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    const QString box = m_prompt->toPlainText().trimmed();
    const QString negative = m_negative->toPlainText().trimmed();
    for (const SavedPrompt& saved : std::as_const(m_savedPrompts)) {
        if (saved.name.compare(name, Qt::CaseInsensitive) == 0 && (saved.prompt != box || saved.negative != negative)
            && QMessageBox::question(this, tr("Save Prompt"),
                                     tr("A prompt named \"%1\" is saved already. Replace it?").arg(saved.name))
                   != QMessageBox::Yes) {
            return;
        }
    }
    savePromptAs(name);
}

void RenderWindow::savePromptAs(const QString& name) {
    const QString trimmed = name.trimmed();
    const QString prompt = m_prompt->toPlainText().trimmed();
    const QString negative = m_negative->toPlainText().trimmed();
    if (trimmed.isEmpty() || prompt.isEmpty()) {
        return;
    }
    bool replaced = false;
    for (SavedPrompt& saved : m_savedPrompts) {
        if (saved.name.compare(trimmed, Qt::CaseInsensitive) == 0) {
            saved.name = trimmed;
            saved.prompt = prompt;
            saved.negative = negative;
            saved.hasNegative = true;
            saved.loras = loraSettings();
            saved.hasLoras = true;
            replaced = true;
        }
    }
    if (!replaced) {
        m_savedPrompts.push_back({trimmed, prompt, negative, true, loraSettings(), true});
    }
    std::sort(m_savedPrompts.begin(), m_savedPrompts.end(), [](const SavedPrompt& a, const SavedPrompt& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    m_pickedPrompt = trimmed;
    storeSavedPrompts();
    fillPromptPicker();
}

void RenderWindow::askDeletePrompt() {
    const int current = savedPromptInBox();
    if (current < 0) {
        return;
    }
    const QString name = m_savedPrompts[current].name;
    if (QMessageBox::question(this, tr("Delete Saved Prompt"), tr("Delete the saved prompt \"%1\"?").arg(name))
        == QMessageBox::Yes) {
        deletePrompt(name);
    }
}

void RenderWindow::deletePrompt(const QString& name) {
    const auto gone = std::remove_if(m_savedPrompts.begin(), m_savedPrompts.end(), [&](const SavedPrompt& saved) {
        return saved.name.compare(name.trimmed(), Qt::CaseInsensitive) == 0;
    });
    if (gone == m_savedPrompts.end()) {
        return;
    }
    m_savedPrompts.erase(gone, m_savedPrompts.end());
    storeSavedPrompts();
    fillPromptPicker();
}

// ---- THE LORAS ------------------------------------------------------------------------------

QVector<QPair<QString, int>> RenderWindow::loraSettings() const {
    QVector<QPair<QString, int>> out;
    for (const LoraSlot& slot : m_loraSlots) {
        out.push_back({slot.key, static_cast<int>(slot.weight->value())});
    }
    return out;
}

QString RenderWindow::loraKeyText() const {
    QStringList parts;
    for (const QPair<QString, int>& slot : loraSettings()) {
        parts << (slot.first.isEmpty() ? QString() : slot.first + QLatin1Char('@') + QString::number(slot.second));
    }
    return parts.join(QLatin1Char('+'));
}

void RenderWindow::applyLoraSettings(const QVector<QPair<QString, int>>& settings) {
    for (int i = 0; i < kLoraSlots; ++i) {
        LoraSlot& slot = m_loraSlots[static_cast<std::size_t>(i)];
        const QPair<QString, int> wanted = i < settings.size() ? settings[i] : QPair<QString, int>();
        slot.key = wanted.first.trimmed();
        const QSignalBlocker quiet(slot.weight);
        slot.weight->setValue(slot.key.isEmpty() ? 100 : qBound(0, wanted.second, kMostLoraWeightPercent));
    }
    fillLoraPickers();
}

void RenderWindow::setLora(int slotIndex, const QString& key) {
    if (slotIndex < 0 || slotIndex >= kLoraSlots) {
        return;
    }
    LoraSlot& slot = m_loraSlots[static_cast<std::size_t>(slotIndex)];
    slot.key = key.trimmed();
    // (A LoRA chosen is put in at its own weight: its settings file's, else 100.)
    EnhanceService* service = enhanceHelperPresent() ? EnhanceService::existing() : nullptr;
    const EnhanceLoraChoice* lora = service != nullptr && !slot.key.isEmpty() ? service->lora(slot.key) : nullptr;
    {
        const QSignalBlocker quiet(slot.weight);
        slot.weight->setValue(lora != nullptr ? lora->weight : 100);
    }
    fillLoraPickers();
    storeSettings();
    applyEnhanceSettings();
}

void RenderWindow::fillLoraPickers() {
    if (m_loraSlots.front().picker == nullptr) {
        return;
    }
    EnhanceService* service = enhanceHelperPresent() ? EnhanceService::existing() : nullptr;
    const QString modelKey = service != nullptr ? service->pickChoice(m_modelKey) : QString();
    const QVector<EnhanceLoraChoice> loras = service != nullptr ? service->loras() : QVector<EnhanceLoraChoice>();
    const int unread = service != nullptr ? static_cast<int>(service->store().unprobedFiles().size()) : 0;
    const QVector<EnhanceRefusedFile> refused =
        service != nullptr ? service->store().refusedLoraFiles() : QVector<EnhanceRefusedFile>();
    if (m_openLoras != nullptr) {
        const QString folder = service != nullptr ? service->lorasFolder()
                                                  : QDir(EnhanceModelStore::defaultModelsFolder())
                                                        .filePath(QLatin1String(EnhanceModelStore::kLorasFolderName));
        m_openLoras->setToolTip(tr("Open the loras folder, where the LoRA lists' LoRAs are: %1\n\nPut a LoRA file in it "
                                   "(.safetensors or .gguf) and it is in the lists the next time a list is opened.")
                                    .arg(QDir::toNativeSeparators(folder)));
    }
    for (LoraSlot& slot : m_loraSlots) {
        QList<MenuPickerButton::Item> items;
        slot.keys.clear();
        items.append({tr("None"), true, tr("No LoRA in this slot")});
        slot.keys << QString();
        int chosen = slot.key.isEmpty() ? 0 : -1;
        for (const EnhanceLoraChoice& lora : loras) {
            const EnhanceLoraFit fit = service->loraFit(lora.key, modelKey);
            QStringList tip;
            if (!fit.note.isEmpty()) {
                tip << fit.note;
            }
            if (!lora.triggerWords.isEmpty()) {
                tip << tr("Trigger words, for the prompt: %1").arg(lora.triggerWords);
            }
            if (lora.weight != 100) {
                tip << tr("Its weight: %1").arg(lora.weight);
            }
            if (!lora.note.isEmpty()) {
                tip << lora.note;
            }
            items.append({fit.usable() ? lora.name : tr("%1 (for another model)").arg(lora.name), false,
                          tip.join(QChar(0x0A)), fit.usable()});
            slot.keys << lora.key;
            if (chosen < 0 && PathRules::samePath(lora.key, slot.key)) {
                chosen = static_cast<int>(items.size()) - 1;
            }
        }
        if (chosen < 0) {
            // The LoRA chosen is not in the list: not read yet, or no longer in the folder. Its
            // entry says which; a run leaves it out meanwhile (EnhanceService::lorasFor).
            const bool there = QFileInfo(slot.key).isFile() && unread > 0;
            items.append({there ? tr("%1 (being read…)").arg(QFileInfo(slot.key).completeBaseName())
                                : tr("%1 (not in the loras folder)").arg(QFileInfo(slot.key).completeBaseName()),
                          false,
                          there ? tr("PoseStudio is reading the file; it can be used once it has been read.")
                                : tr("The LoRA %1 is not in the loras folder: a run leaves it out.")
                                      .arg(QDir::toNativeSeparators(slot.key)),
                          false});
            slot.keys << QString();
            chosen = static_cast<int>(items.size()) - 1;
        }
        if (unread > 0) {
            items.append({unread == 1 ? tr("Reading 1 new file…") : tr("Reading %1 new files…").arg(unread), false,
                          tr("New files in the folders are being looked at; the ones that are LoRAs appear here."),
                          false});
            slot.keys << QString();
        } else if (loras.isEmpty()) {
            items.append({tr("No LoRA in the loras folder"), false,
                          tr("Put a LoRA (.safetensors) made for the chosen model in the AI models folder's loras folder "
                             "(Open LoRAs Folder, below), and it is in this list the next time the list is opened."),
                          false});
            slot.keys << QString();
        }
        if (!refused.isEmpty()) {
            // (What else the loras folder holds — a model put there, a file that is no LoRA — greyed,
            // so a file put in it is never simply missing from the list.)
            constexpr int kMostListed = 20;
            QStringList lines;
            for (int r = 0; r < refused.size() && r < kMostListed; ++r) {
                lines << QStringLiteral("%1: %2").arg(QFileInfo(refused[r].path).fileName(), refused[r].reason);
            }
            if (refused.size() > kMostListed) {
                lines << tr("… and %1 more").arg(refused.size() - kMostListed);
            }
            items.append({refused.size() == 1 ? tr("1 other file is no LoRA") : tr("%1 other files are no LoRA").arg(refused.size()),
                          false, lines.join(QLatin1Char('\n')), false});
            slot.keys << QString();
        }
        slot.picker->setItems(items);
        slot.picker->setCurrentIndex(chosen); // (silent)
    }
    syncLoraControls();
}

void RenderWindow::syncLoraControls() {
    if (m_loraSlots.front().picker == nullptr) {
        return;
    }
    const bool helper = enhanceHelperPresent();
    EnhanceService* service = helper ? EnhanceService::existing() : nullptr;
    const QString modelKey = service != nullptr ? service->pickChoice(m_modelKey) : QString();
    for (LoraSlot& slot : m_loraSlots) {
        const bool chosen = !slot.key.isEmpty();
        slot.caption->setEnabled(helper);
        slot.picker->setEnabled(helper);
        slot.weightCaption->setEnabled(helper && chosen);
        slot.weight->setEnabled(helper && chosen);
        slot.weightRestore->setEnabled(helper && chosen);
        const EnhanceLoraChoice* lora = service != nullptr && chosen ? service->lora(slot.key) : nullptr;
        slot.weightRestore->setToolTip(tr("Back to %1").arg(lora != nullptr ? lora->weight : 100));
        // (The caption says why a LoRA chosen will be left out: made for another model than the one
        // chosen since, or gone from the folder.)
        QString why;
        if (chosen && service != nullptr) {
            const EnhanceLoraFit fit = service->loraFit(slot.key, modelKey);
            if (!fit.usable()) {
                why = tr("Left out of a run: %1").arg(fit.note);
            }
        }
        slot.caption->setToolTip(why.isEmpty() ? slot.picker->toolTip() : why);
    }
}

void RenderWindow::openModelsFolder() {
    EnhanceService* service = enhanceHelperPresent() ? EnhanceService::instance() : nullptr;
    const QString folder = service != nullptr ? service->modelsFolder() : EnhanceModelStore::defaultModelsFolder();
    if (RunMode::isolated()) {
        // (A scripted run opens no window of another program: it says which folder it would open.)
        qInfo().noquote() << "[enhance] the models folder:" << QDir::toNativeSeparators(folder);
        return;
    }
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

QUrl RenderWindow::lorasPageForModel(QStringList* baseModels) const {
    EnhanceService* service = enhanceHelperPresent() ? EnhanceService::instance() : nullptr;
    const EnhanceModelChoice* choice = service != nullptr ? service->choice(service->pickChoice(m_modelKey)) : nullptr;
    if (choice == nullptr)
        return QUrl();
    // (What a model's maker calls it: the name it is shown under, and its file's or its
    // manifest's name — a standard model's key is "standard:<id>", a user's model's its path.)
    QStringList names{choice->name};
    names.append(choice->standard ? choice->manifestId : QFileInfo(choice->key).completeBaseName());
    const QStringList bases = civitai::loraBaseModelsFor(choice->family, names);
    if (baseModels != nullptr)
        *baseModels = bases;
    return civitai::lorasPage(bases);
}

void RenderWindow::findModelsOnline() {
    const QUrl url = civitai::modelsPage();
    if (RunMode::isolated()) {
        // (A scripted run opens no window of another program: it says which page it would open.)
        qInfo().noquote() << "[enhance] the models page:" << url.toString(QUrl::FullyEncoded);
        return;
    }
    QDesktopServices::openUrl(url);
}

void RenderWindow::findLorasOnline() {
    const QUrl url = lorasPageForModel();
    if (url.isEmpty())
        return;
    if (RunMode::isolated()) {
        qInfo().noquote() << "[enhance] the LoRAs page:" << url.toString(QUrl::FullyEncoded);
        return;
    }
    QDesktopServices::openUrl(url);
}

void RenderWindow::openLorasFolder() {
    EnhanceService* service = enhanceHelperPresent() ? EnhanceService::instance() : nullptr;
    const QString folder = service != nullptr ? service->lorasFolder()
                                              : QDir(EnhanceModelStore::defaultModelsFolder())
                                                    .filePath(QLatin1String(EnhanceModelStore::kLorasFolderName));
    if (RunMode::isolated()) {
        // (A scripted run opens no window of another program: it says which folder it would open.)
        qInfo().noquote() << "[enhance] the LoRAs folder:" << QDir::toNativeSeparators(folder);
        return;
    }
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

void RenderWindow::closeEvent(QCloseEvent* event) {
    // Closing the window is not stopping the render: it goes on, and the window shows it again
    // when it is reopened. (Quitting the application ends it — the session is this window's.)
    // A prompt or a seed typed and never rendered with is kept for next time.
    takeSeedText();
    takeBoxPrompt();
    event->accept();
}

} // namespace pose
