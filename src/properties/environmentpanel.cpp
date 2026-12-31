// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file environmentpanel.cpp
 * @brief Implementation of EnvironmentPanel. See environmentpanel.h.
 */

#include "environmentpanel.h"

#include "angledial.h"
#include "builtinlibrary.h"
#include "constants.h"
#include "dragnumberbox.h"
#include "gradientbar.h"
#include "hdriselector.h"
#include "importformats.h"
#include "librarypaths.h"
#include "menupickerbutton.h"
#include "preferencesmanager.h"
#include "propertyrows.h"
#include "runmode.h"
#include "segmentedbuttons.h"
#include "viewportwidget.h"

#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace pose {

// The group, restore-button and row builders are the properties tabs' shared ones (propertyrows.h):
// one builder for every row kind, so the dials, the HDRI row and the backdrop-mode row — and the
// other tabs' rows — can't drift apart in margins or spacing.
using propertyrows::makeRestoreButton;
using propertyrows::rowWithRestore;

namespace {

/// The Color mode's two colors (LINEAR, as LightingSettings keeps them): @p which 0 = color 1.
glm::vec3 backdropColorOf(const LightingSettings& s, int which) {
    return which == 0 ? glm::vec3(s.backdropColorR, s.backdropColorG, s.backdropColorB)
                      : glm::vec3(s.backdropColor2R, s.backdropColor2G, s.backdropColor2B);
}
void setBackdropColorOf(LightingSettings& s, int which, const glm::vec3& c) {
    (which == 0 ? s.backdropColorR : s.backdropColor2R) = c.x;
    (which == 0 ? s.backdropColorG : s.backdropColor2G) = c.y;
    (which == 0 ? s.backdropColorB : s.backdropColor2B) = c.z;
}

} // namespace

EnvironmentPanel::EnvironmentPanel(ViewportWidget* viewport, QWidget* parent)
    : QWidget(parent), m_viewport(viewport), m_folds(Constants::PREF_ENVIRONMENT_GROUPS_OPEN, "environment.group") {
    setObjectName(QStringLiteral("EnvironmentPanel"));
    setProperty("testId", QStringLiteral("environment.panel")); // (the scripted `ui call`: setBackdropColor1Rgb …)
    buildUi();
    if (m_viewport) {
        applyRestoredBackdrop(m_viewport->backdropImage()); // (a picture the window already has)
        // Undo/redo of a lighting edit applies renderer-side in the viewport; mirror it here so
        // the dials and checkboxes track the restored state.
        connect(m_viewport, &ViewportWidget::lightingRestored, this,
                &EnvironmentPanel::applyRestoredSettings);
        // A loaded project's panorama (File → Open): the caption follows it — setCurrentPath, not a
        // pick, so the selector does not ask the viewport to bake what it just baked.
        connect(m_viewport, &ViewportWidget::environmentRestored, this,
                [this](const QString& path) { m_hdri->setCurrentPath(path); });
        // The image backdrop's picture as the window has it (an undo, File → New, a loaded
        // project, a scripted `backdrop`): mirrored, never re-pushed.
        connect(m_viewport, &ViewportWidget::backdropImageRestored, this, &EnvironmentPanel::applyRestoredBackdrop);
        // A picture that cannot be read: said once, where the user chose it. (A scripted or
        // probing run says it in the log alone — a modal box would hold the script.)
        connect(m_viewport, &ViewportWidget::backdropImageFailed, this, [this](const QString& path, const QString& why) {
            if (RunMode::isolated()) {
                return;
            }
            QMessageBox::warning(this, tr("Backdrop Not Shown"),
                                 tr("The picture %1 could not be read as a backdrop (%2).")
                                     .arg(QFileInfo(path).fileName(), why.isEmpty() ? tr("unknown format") : why));
        });
    }
}

DragNumberBox* EnvironmentPanel::addValueRow(QFormLayout* form, const QString& label, const QString& tip, double min,
                                             double max, double step,
                                             float LightingSettings::*member) {
    propertyrows::ScrubRow row = propertyrows::makeScrubRow(label, tip, min, max, step, step >= 1.0 ? 0 : 2);
    row.form = form;
    m_labelColumn.add(row.label);
    DragNumberBox* const box = row.box;
    box->setValue(m_settings.*member);
    box->setProperty("testId", QStringLiteral("environment.dial")); // (the scripted `ui`: the dials in the tab's order)
    // Undo bracketing: one entry per completed gesture (scrub or type-in), not one per increment
    // — the box brackets user-driven changes with these signals around its valueChanged stream.
    connect(box, &DragNumberBox::editingStarted, this, &EnvironmentPanel::beginSettingsEdit);
    connect(box, &DragNumberBox::editingFinished, this, &EnvironmentPanel::commitSettingsEdit);
    // Live push: every value the box lands on updates the member and goes to the viewport.
    connect(box, &DragNumberBox::valueChanged, this, [this, member](double d) {
        // (A value set outside the box's own bracket — the scripted test's `ui set` — is a whole
        // gesture of its own, as on the Cartoon tab. Every setValue of the tab's own is inside a
        // bracket or behind a signal blocker.)
        const bool bracketed = m_edit.open();
        if (!bracketed) {
            beginSettingsEdit();
        }
        m_settings.*member = static_cast<float>(d);
        pushSettings();
        if (!bracketed) {
            commitSettingsEdit();
        }
    });

    // Per-row restore: snaps just this dial back to its LightingSettings default. setValue on a
    // changed box fires valueChanged, which pushes the updated settings live exactly like a hand
    // edit (and no-ops when already at the default).
    row.restore->setProperty("testId", QStringLiteral("environment.restore")); // (… and their restore buttons, in the same order)
    connect(row.restore, &QToolButton::clicked, this, [this, box, member]() {
        beginSettingsEdit();
        box->setValue(LightingSettings().*member);
        commitSettingsEdit(); // registers no entry if the dial was already at its default
    });

    form->addRow(row.label, row.field);
    m_dials.push_back({row, member});
    return box;
}

QCheckBox* EnvironmentPanel::addToggleRow(QFormLayout* form, const QString& label, const QString& tip,
                                          bool LightingSettings::*member) {
    auto* box = new QCheckBox(label);
    box->setToolTip(tip);
    box->setChecked(m_settings.*member);
    box->setProperty("testId", QStringLiteral("environment.toggle")); // (0 the tonemap, 1 the shadows)
    form->addRow(QString(), box);
    connect(box, &QCheckBox::toggled, this, [this, member](bool on) {
        beginSettingsEdit(); // a toggle is a complete gesture in itself
        m_settings.*member = on;
        pushSettings();
        commitSettingsEdit();
        syncRowStates(); // (the shadow's rows grey with its switch)
    });
    m_toggles.push_back({box, member});
    return box;
}

void EnvironmentPanel::buildUi() {
    const propertyrows::ScrollColumn tab = propertyrows::makeScrollColumn(this, QStringLiteral("EnvironmentContent"), 12);
    QVBoxLayout*                     col = tab.column;

    // --- Environment ---
    QFormLayout* env = m_folds.add(col, tr("Environment")).form;
    buildEnvironmentRow(env);
    addValueRow(env, tr("Rotation (°)"),
                tr("Turns the environment about the figure. In the PBR mode the key light turns with it, so the sun "
                   "stays where the backdrop shows it."),
                0.0, 360.0, 1.0, &LightingSettings::environmentRotationDeg);

    // --- Backdrop (what is drawn behind the figure: the environment in the PBR modes, or a
    // picture in every mode). The rows of the mode that is not chosen are hidden (syncRowStates).
    QFormLayout* backdrop = m_folds.add(col, tr("Backdrop")).form;
    m_backdropForm = backdrop;
    buildBackdropModeRow(backdrop);
    addValueRow(backdrop, tr("Blur"), tr("Defocuses the backdrop, in steps; 0 is sharp."), 0.0, 4.0, 0.05,
                &LightingSettings::backdropBlur);
    addValueRow(backdrop, tr("Brightness"),
                tr("The backdrop's own exposure — turn the background a stop down without darkening the figure."), 0.0, 2.0,
                0.01, &LightingSettings::backdropBrightness);
    addValueRow(backdrop, tr("Dome radius"),
                tr("The size of the dome in metres. Smaller domes bring the floor's features closer."), 2.0, 100.0, 0.5,
                &LightingSettings::domeRadius);
    // The Image mode's rows (scene/backdropimage.h says what each does to the picture).
    buildBackdropImageRows(backdrop);
    addValueRow(backdrop, tr("Zoom (%)"),
                tr("Enlarges the picture about the middle of the frame; 100 is the size the fit gives it."), 10.0, 400.0,
                1.0, &LightingSettings::backdropImageZoom)
        ->setOrigin(100.0);
    addValueRow(backdrop, tr("Offset X (%)"),
                tr("Moves the picture right (positive) or left, as a share of the frame's width."), -100.0, 100.0, 1.0,
                &LightingSettings::backdropImageOffsetX)
        ->setScrubSpan(50.0);
    addValueRow(backdrop, tr("Offset Y (%)"),
                tr("Moves the picture up (positive) or down, as a share of the frame's height."), -100.0, 100.0, 1.0,
                &LightingSettings::backdropImageOffsetY)
        ->setScrubSpan(50.0);
    addValueRow(backdrop, tr("Brightness (%)"),
                tr("The picture's light: 50 is a stop darker, 200 a stop brighter. The figure's lighting is unaffected."),
                0.0, 200.0, 1.0, &LightingSettings::backdropImageBrightness)
        ->setOrigin(100.0);
    addValueRow(backdrop, tr("Contrast (%)"), tr("The picture's contrast about mid grey; 0 is flat grey."), 0.0, 200.0,
                1.0, &LightingSettings::backdropImageContrast)
        ->setOrigin(100.0);
    addValueRow(backdrop, tr("Saturation (%)"), tr("The picture's color: 0 is black and white, 200 twice the color."),
                0.0, 200.0, 1.0, &LightingSettings::backdropImageSaturation)
        ->setOrigin(100.0);
    addValueRow(backdrop, tr("Blur (%)"),
                tr("Puts the picture out of focus behind the figure, as a long lens does; 0 is sharp."), 0.0, 100.0, 1.0,
                &LightingSettings::backdropImageBlur);
    // The Color mode's rows (scene/backdropimage.h: ColorFill says what each does).
    buildBackdropColorRows(backdrop);

    // --- Exposure & Tone ---
    QFormLayout* tone = m_folds.add(col, tr("Exposure && Tone")).form; // && — a lone & becomes an accelerator underline
    addValueRow(tone, tr("Exposure"), tr("Overall brightness of the lit picture."), 0.0, 3.0, 0.01, &LightingSettings::exposure);
    addToggleRow(tone, tr("ACES filmic tonemap"),
                 tr("The filmic curve that keeps bright highlights from clipping. Off, colors are simply clamped."),
                 &LightingSettings::tonemap);

    // --- Image-Based Lighting ---
    QFormLayout* ibl = m_folds.add(col, tr("Image-Based Lighting")).form;
    addValueRow(ibl, tr("Diffuse"), tr("How strongly the environment lights the scene: the soft light that fills the figure, and what shiny "
                   "surfaces reflect of it."), 0.0, 3.0, 0.01,
                &LightingSettings::diffuseIntensity);
    addValueRow(ibl, tr("Specular"), tr("How strongly the environment reflects in the surfaces, on top of the Diffuse setting: at 1 as a render "
                   "reflects it. A render does not read this setting."), 0.0, 2.0, 0.01,
                &LightingSettings::specularIntensity);
    addValueRow(ibl, tr("Ambient fill"), tr("A flat lift of the shadows."), 0.0, 1.0, 0.01, &LightingSettings::ambientFill);

    // --- Key Light ---
    QFormLayout* key = m_folds.add(col, tr("Key Light")).form;
    addValueRow(key, tr("Intensity"),
                tr("The brightness of the key light: the one direct light — the sun, a window, a lamp — and the one "
                   "light whose shadow the PBR Shaded mode draws. At 0 the scene is lit by the environment and your own "
                   "lights alone."),
                0.0, 5.0, 0.05, &LightingSettings::keyIntensity);
    addValueRow(key, tr("Azimuth (°)"),
                tr("Where the key light comes from around the figure: 0 is straight from the camera's home side; turn "
                   "it either way to walk the light around. Re-aimed at the environment's sun when you switch HDRIs."),
                -180.0, 180.0, 1.0, &LightingSettings::keyAzimuthDeg);
    addValueRow(key, tr("Elevation (°)"),
                tr("The key light's height above the horizon. Re-aimed at the environment's sun when you switch HDRIs."),
                0.0, 85.0, 1.0, &LightingSettings::keyElevationDeg);

    // --- Shadow (the key light's shadows: figure self-shadowing + the PCSS ground shadow) ---
    QFormLayout* shadow = m_folds.add(col, tr("Shadow")).form;
    addToggleRow(shadow, tr("Enable shadows"),
                 tr("The key light's shadow, both on the figure and on the floor. Off skips the shadow entirely."),
                 &LightingSettings::shadowsEnabled);
    addValueRow(shadow, tr("Intensity"), tr("How dark the shadow is."), 0.0, 1.0, 0.01, &LightingSettings::shadowIntensity);
    addValueRow(shadow, tr("Softness"), tr("How quickly the shadow blurs with distance from the contact point."), 0.0, 1.0, 0.01,
                &LightingSettings::shadowSoftness);
    addValueRow(shadow, tr("Reach"), tr("The distance in metres over which the floor shadow fades out."), 1.0, 25.0, 0.5,
                &LightingSettings::shadowReach);

    // --- Skin & Rim (PBR-mode accents) ---
    QFormLayout* accents = m_folds.add(col, tr("Skin && Rim")).form;
    addValueRow(accents, tr("Subsurface"),
                tr("How far the key light wraps past the terminator on skin — the cheap translucency that makes skin "
                   "read as flesh. 0 is an opaque surface."),
                0.0, 1.0, 0.01, &LightingSettings::subsurface);
    addValueRow(accents, tr("Rim light"),
                tr("A photographic rim light from behind, separating the figure from the background. 0 is off."), 0.0, 1.5,
                0.01, &LightingSettings::rimIntensity);

    // --- Reset ---
    auto* reset = new QPushButton(tr("Restore All Defaults"));
    reset->setObjectName(QStringLiteral("PropertyResetButton"));
    reset->setProperty("testId", QStringLiteral("environment.reset"));
    col->addWidget(reset, 0, Qt::AlignLeft);
    connect(reset, &QPushButton::clicked, this, &EnvironmentPanel::resetToDefaults);

    col->addStretch(1);
    tab.finish();
    syncBackdropColorUi();
    syncRowStates();
}

void EnvironmentPanel::buildEnvironmentRow(QFormLayout* form) {
    m_hdri = new HdriSelector;
    m_hdri->setProperty("testId", QStringLiteral("environment.hdri"));
    const QString hdriTip = tr("The panorama that lights the scene. Switching it re-aims the key light at the "
                               "environment's sun; it is not an undo step.");
    m_hdri->setToolTip(hdriTip);
    // A pick (or a restore to the default) loads the panorama: an IBL re-bake in the viewport,
    // off the GUI thread. Deliberately NOT on the undo stack, like any HDRI switch.
    connect(m_hdri, &HdriSelector::chosen, this, [this](const QString& path) {
        if (m_viewport) {
            m_viewport->setEnvironment(path);
        }
    });

    // Restore-default for the HDRI row: back to the stock/first panorama (the same resolution the
    // viewport uses at startup). The selector skips it when already there — switching HDRIs
    // re-bakes the IBL, so a no-op click shouldn't cost a bake.
    auto* restore = makeRestoreButton();
    connect(restore, &QToolButton::clicked, m_hdri, &HdriSelector::restoreDefault);

    QWidget* field = rowWithRestore(m_hdri, restore);
    form->addRow(tr("HDRI"), field);
    if (auto* label = qobject_cast<QLabel*>(form->labelForField(field))) {
        label->setToolTip(hdriTip);
        m_labelColumn.add(label);
    }
}

void EnvironmentPanel::buildBackdropModeRow(QFormLayout* form) {
    m_backdropMode = new MenuPickerButton;
    // The HDRI selector's field look, deliberately: the QSS ID selector styles every widget with
    // that object name identically (nothing looks widgets up by it), so the mode picker and the
    // HDRI field above it are one kind of field.
    propertyrows::stylePickerField(m_backdropMode);
    m_backdropMode->setProperty("testId", QStringLiteral("environment.backdrop")); // (the scripted `ui pick`: 0 Off, 1 Environment, 2 Dome, 3 Image, 4 Color)
    // Entries in LightingSettings::backdropMode order (0 = Off, 1 = Environment, 2 = Dome,
    // 3 = Image, 4 = Color); the items that need a word of their own carry a tooltip.
    m_backdropMode->setItems({
        {tr("Off")},
        {tr("Environment")},
        {tr("Dome"), false, tr("Ground-projected dome: the figure stands on the environment's floor")},
        {tr("Image"), false, tr("A picture behind the figure, in every shading mode and in a render")},
        {tr("Color"), false, tr("One color, or two in a gradient, behind the figure in every shading mode and in a render")},
    });
    const QString modeTip = tr("What is drawn behind the figure; the lighting is unaffected. Off keeps the plain viewport "
                               "grey. Environment shows the panorama all around, as an infinite sphere, and Dome projects its "
                               "ground onto the floor, so the figure stands on the environment's floor (both in the PBR "
                               "modes). Image puts a picture behind the figure, and Color one color or a two-color gradient, "
                               "in every shading mode and in a render, with the figure's shadow on it.");
    m_backdropMode->setToolTip(modeTip);
    connect(m_backdropMode, &MenuPickerButton::currentChanged, this,
            &EnvironmentPanel::setBackdropMode);
    syncBackdropModeUi();

    auto* restore = makeRestoreButton();
    connect(restore, &QToolButton::clicked, this,
            [this]() { setBackdropMode(LightingSettings().backdropMode); });

    QWidget* field = rowWithRestore(m_backdropMode, restore);
    form->addRow(tr("Mode"), field);
    if (auto* label = qobject_cast<QLabel*>(form->labelForField(field))) {
        label->setToolTip(modeTip);
        m_labelColumn.add(label);
    }
}

void EnvironmentPanel::buildBackdropImageRows(QFormLayout* form) {
    // --- The picture: a file field (the chosen file's name, read only) and Browse…, which opens
    // the system's file dialog — a plain file choice, at the user's word (2026-12-13; it was the
    // HDRI menu's thumbnail list over the Backdrops folders). The stock pictures are reached by
    // the dialog starting in their folder, and from the library browsers (a double-click).
    m_backdropPicture = new QLineEdit;
    m_backdropPicture->setObjectName(QStringLiteral("PropertyFileField"));
    m_backdropPicture->setReadOnly(true);
    // (No focus: a focused field would keep letters the window's shortcuts want — B / S / T —
    // and there is nothing to type here. The whole path is the tooltip.)
    m_backdropPicture->setFocusPolicy(Qt::NoFocus);
    m_backdropPicture->setPlaceholderText(tr("None"));
    m_backdropPicture->setProperty("testId", QStringLiteral("environment.backdropimage"));
    const QString pictureTip = tr("The picture behind the figure: any picture on disk, chosen with Browse… (the built-in "
                                  "library's are in its Backdrops folder, where the dialog first opens). Choosing one turns "
                                  "the Image mode on; the cross removes it.");
    auto* browse = new QPushButton(tr("Browse…"));
    browse->setObjectName(QStringLiteral("PropertyResetButton")); // (the side panel's one plain-button look)
    browse->setProperty("testId", QStringLiteral("environment.backdropbrowse"));
    browse->setToolTip(tr("Choose the backdrop's picture with the system's file dialog"));
    connect(browse, &QPushButton::clicked, this, &EnvironmentPanel::browseBackdropImage);
    // The row's end button REMOVES the picture (the user's word, 2026-12-13: an x, not a restore
    // — the backdrop starts with no picture, so there is nothing to restore to). The Image mode
    // stays, showing the plain grey; greyed while there is no picture (showBackdropImage).
    m_backdropClear = makeRestoreButton(); // (the restore button's look and size, another icon)
    m_backdropClear->setIcon(QIcon(QStringLiteral(":/resources/icons/clear.png")));
    m_backdropClear->setToolTip(tr("Remove the picture"));
    m_backdropClear->setProperty("testId", QStringLiteral("environment.backdropclear"));
    connect(m_backdropClear, &QToolButton::clicked, this, [this]() { chooseBackdropImage(QString()); });
    auto* pictureField = new QWidget;
    auto* pictureRow = new QHBoxLayout(pictureField);
    pictureRow->setContentsMargins(0, 0, 0, 0);
    pictureRow->setSpacing(4);
    pictureRow->addWidget(m_backdropPicture, 1);
    pictureRow->addWidget(browse, 0);
    pictureRow->addWidget(m_backdropClear, 0);
    showBackdropImage(m_backdropImage);
    form->addRow(tr("Picture"), pictureField);
    if (auto* label = qobject_cast<QLabel*>(form->labelForField(pictureField))) {
        label->setToolTip(pictureTip);
        m_labelColumn.add(label);
    }

    // --- The fit: Fill / Fit / Stretch (LightingSettings::backdropImageFit's order).
    m_backdropFit = new MenuPickerButton;
    propertyrows::stylePickerField(m_backdropFit);
    m_backdropFit->setProperty("testId", QStringLiteral("environment.backdropfit")); // (the scripted `ui pick`: 0 Fill, 1 Fit, 2 Stretch)
    m_backdropFit->setItems({
        {tr("Fill"), false, tr("The picture covers the whole frame; what does not fit is cropped")},
        {tr("Fit"), false, tr("The whole picture is shown; the frame's grey shows beside it")},
        {tr("Stretch"), false, tr("The picture is stretched to the frame's shape")},
    });
    const QString fitTip = tr("How the picture meets the frame's shape. Fill covers the frame and crops what is over, Fit "
                              "shows the whole picture with grey beside it, Stretch distorts it to the frame.");
    m_backdropFit->setToolTip(fitTip);
    connect(m_backdropFit, &MenuPickerButton::currentChanged, this, &EnvironmentPanel::setBackdropFit);
    auto* fitRestore = makeRestoreButton();
    connect(fitRestore, &QToolButton::clicked, this, [this]() { setBackdropFit(LightingSettings().backdropImageFit); });
    QWidget* fitField = rowWithRestore(m_backdropFit, fitRestore);
    form->addRow(tr("Fit"), fitField);
    if (auto* label = qobject_cast<QLabel*>(form->labelForField(fitField))) {
        label->setToolTip(fitTip);
        m_labelColumn.add(label);
    }
}

void EnvironmentPanel::chooseBackdropImage(const QString& path) {
    // A picture chosen is a picture SHOWN: the Image mode comes on with it, one undo step. An
    // empty path removes the picture and leaves the mode as it is (the row's x).
    if (path == m_backdropImage && (path.isEmpty() || m_settings.backdropMode == kBackdropImage)) {
        return; // nothing changes: no edit, no undo entry
    }
    beginSettingsEdit();
    m_backdropImage = path;
    showBackdropImage(path); // (the field: a restore button's pick goes through here too)
    if (!path.isEmpty()) {
        m_settings.backdropMode = kBackdropImage;
    }
    if (m_viewport) {
        m_viewport->setBackdropImage(path); // (the picture before the mode: the mode's push then shows it at once)
    }
    syncBackdropModeUi();
    pushSettings();
    commitSettingsEdit();
    syncRowStates();
}

void EnvironmentPanel::showBackdropImage(const QString& path) {
    if (m_backdropPicture == nullptr) {
        return;
    }
    m_backdropPicture->setText(path.isEmpty() ? QString() : QFileInfo(path).fileName());
    m_backdropPicture->setCursorPosition(0); // (a long name shows its start)
    m_backdropPicture->setToolTip(path.isEmpty() ? tr("No picture chosen") : QDir::toNativeSeparators(path));
    if (m_backdropClear != nullptr) {
        m_backdropClear->setEnabled(!path.isEmpty());
    }
}

void EnvironmentPanel::browseBackdropImage() {
    // Where the dialog opens: on the picture shown (its folder, the file selected), else where a
    // picture was last chosen, else the built-in library's Backdrops folder — the stock pictures —
    // or, in a copy without them, the user library's.
    PreferencesManager& prefs = PreferencesManager::instance();
    QString start;
    if (!m_backdropImage.isEmpty() && QFileInfo::exists(m_backdropImage)) {
        start = m_backdropImage;
    } else {
        const QString stock = BuiltInLibrary::backdropDirectory();
        start = prefs.rememberedDirectory(Constants::PREF_LAST_BACKDROP_DIR,
                                          QFileInfo::exists(stock) ? stock : LibraryPaths::backdropDirectory());
    }
    const QString file = QFileDialog::getOpenFileName(
        window(), tr("Choose a Backdrop Picture"), start,
        tr("Pictures (%1)").arg(ImportFormats::namePatterns(ImportFormats::backdropImageExtensions()).join(QLatin1Char(' '))));
    if (file.isEmpty()) {
        return; // cancelled
    }
    prefs.setValue(Constants::PREF_LAST_BACKDROP_DIR, QFileInfo(file).absolutePath());
    chooseBackdropImage(QDir::cleanPath(file)); // (the picture already shown changes nothing there)
}

void EnvironmentPanel::setBackdropImageFile(const QString& path) {
    if (path.isEmpty()) {
        return;
    }
    chooseBackdropImage(path);
}

void EnvironmentPanel::setBackdropFit(int fit) {
    fit = std::clamp(fit, 0, kBackdropFitCount - 1);
    beginSettingsEdit();
    m_settings.backdropImageFit = fit;
    syncBackdropModeUi();
    pushSettings();
    commitSettingsEdit();
}

void EnvironmentPanel::buildBackdropColorRows(QFormLayout* form) {
    // --- The fill: one color, or two in a linear or a radial gradient — a segmented choice, the
    // three seen at once (LightingSettings::backdropColorFill's order).
    m_backdropFill = new SegmentedButtons;
    m_backdropFill->setItems({tr("Solid"), tr("Linear"), tr("Radial")},
                             {tr("One color over the whole frame"),
                              tr("Two colors blended along a line across the frame, at the Angle"),
                              tr("Two colors blended out from the Center, in a circle")});
    m_backdropFill->setProperty("testId", QStringLiteral("environment.backdropfill")); // (the scripted `ui call … choose <n>`: 0 Solid, 1 Linear, 2 Radial)
    const QString fillTip = tr("Solid fills the frame with one color; Linear and Radial blend two colors across it — along "
                               "a line at the Angle, or out from the Center in a circle.");
    connect(m_backdropFill, &SegmentedButtons::currentChanged, this, &EnvironmentPanel::setBackdropFill);
    auto* fillRestore = makeRestoreButton();
    fillRestore->setProperty("testId", QStringLiteral("environment.fillrestore"));
    connect(fillRestore, &QToolButton::clicked, this, [this]() { setBackdropFill(LightingSettings().backdropColorFill); });
    m_fillField = rowWithRestore(m_backdropFill, fillRestore);
    form->addRow(tr("Fill"), m_fillField);
    if (auto* label = qobject_cast<QLabel*>(form->labelForField(m_fillField))) {
        label->setToolTip(fillTip);
        m_labelColumn.add(label);
    }

    // --- The two colors: the app's color rows (colorswatch.h), each with its restore. Color 2
    // is shown for a gradient alone (syncRowStates).
    const QString colorTip[2] = {
        tr("The backdrop's color — with a gradient, the color it starts with. Click to choose it."),
        tr("The color a gradient ends with. Click to choose it."),
    };
    for (int which = 0; which < 2; ++which) {
        m_colorLabel[which] = new QLabel(which == 0 ? tr("Color") : tr("Color 2"));
        m_colorLabel[which]->setToolTip(colorTip[which]);
        m_labelColumn.add(m_colorLabel[which]);
        m_colorSwatch[which] = colorswatch::makeSwatch();
        m_colorSwatch[which]->setToolTip(colorTip[which]);
        m_colorSwatch[which]->setProperty("testId", QStringLiteral("environment.backdropcolor")); // (0 color 1, 1 color 2)
        connect(m_colorSwatch[which], &QPushButton::clicked, this, [this, which]() { pickBackdropColor(which); });
        auto* restore = makeRestoreButton();
        restore->setToolTip(tr("Back to the default color"));
        connect(restore, &QToolButton::clicked, this, [this, which]() {
            beginSettingsEdit();
            setBackdropColorOf(m_settings, which, backdropColorOf(LightingSettings(), which));
            pushSettings();
            commitSettingsEdit(); // (no entry if it was the default already)
            syncBackdropColorUi();
        });
        m_colorField[which] = rowWithRestore(m_colorSwatch[which], restore);
        form->addRow(m_colorLabel[which], m_colorField[which]);
    }

    // --- The gradient: the bar (each color's stop a handle on it) over the two stops' number
    // boxes, one under each end — the layout of a gradient editor. One restore for both stops.
    const QString gradientTip = tr("The gradient as it is drawn. Drag a handle to move where its color stands (0 is the "
                                   "start of the gradient, 100 its end); click a handle to choose its color. With Shift a "
                                   "drag moves by tenths.");
    m_gradientBar = new GradientBar;
    m_gradientBar->setToolTip(gradientTip);
    m_gradientBar->setProperty("testId", QStringLiteral("environment.gradient")); // (the scripted `ui call … moveStartTo / moveEndTo <percent>`)
    connect(m_gradientBar, &GradientBar::dragStarted, this, &EnvironmentPanel::beginSettingsEdit);
    connect(m_gradientBar, &GradientBar::dragFinished, this, &EnvironmentPanel::commitSettingsEdit);
    connect(m_gradientBar, &GradientBar::stopsChanged, this, &EnvironmentPanel::setGradientStops);
    connect(m_gradientBar, &GradientBar::stopClicked, this, &EnvironmentPanel::pickBackdropColor);
    auto* stops = new QHBoxLayout;
    stops->setContentsMargins(0, 0, 0, 0);
    stops->setSpacing(4);
    const QString stopTip[2] = {tr("Where color 1 stands along the gradient, in percent"),
                                tr("Where color 2 stands along the gradient, in percent")};
    for (int which = 0; which < 2; ++which) {
        auto* box = new DragNumberBox;
        box->setRange(0.0, 100.0);
        box->setSingleStep(1.0);
        box->setDecimals(0);
        box->setFineStep(0.1);
        box->setFixedWidth(58);
        box->setToolTip(stopTip[which]);
        box->setProperty("testId", QStringLiteral("environment.gradientstop")); // (0 color 1's, 1 color 2's)
        box->setValue(which == 0 ? m_settings.backdropGradientStart : m_settings.backdropGradientEnd);
        connect(box, &DragNumberBox::editingStarted, this, &EnvironmentPanel::beginSettingsEdit);
        connect(box, &DragNumberBox::editingFinished, this, &EnvironmentPanel::commitSettingsEdit);
        connect(box, &DragNumberBox::valueChanged, this, [this, which](double d) {
            // (A value set outside the box's own bracket — the scripted `ui set` — is a whole
            // gesture of its own, as addValueRow's rows do.)
            const bool bracketed = m_edit.open();
            if (!bracketed) {
                beginSettingsEdit();
            }
            setGradientStops(which == 0 ? d : m_settings.backdropGradientStart, which == 1 ? d : m_settings.backdropGradientEnd);
            if (!bracketed) {
                commitSettingsEdit();
            }
        });
        m_stopBox[which] = box;
    }
    stops->addWidget(m_stopBox[0], 0);
    stops->addStretch(1);
    stops->addWidget(m_stopBox[1], 0);
    auto* gradient = new QWidget;
    auto* gradientColumn = new QVBoxLayout(gradient);
    gradientColumn->setContentsMargins(0, 0, 0, 0);
    gradientColumn->setSpacing(3);
    gradientColumn->addWidget(m_gradientBar);
    gradientColumn->addLayout(stops);
    auto* stopsRestore = makeRestoreButton();
    stopsRestore->setToolTip(tr("Both stops back to 0 and 100"));
    stopsRestore->setProperty("testId", QStringLiteral("environment.gradientrestore"));
    connect(stopsRestore, &QToolButton::clicked, this, [this]() {
        beginSettingsEdit();
        const LightingSettings defaults;
        setGradientStops(defaults.backdropGradientStart, defaults.backdropGradientEnd);
        commitSettingsEdit();
    });
    m_gradientField = rowWithRestore(gradient, stopsRestore);
    m_gradientLabel = new QLabel(tr("Gradient"));
    m_gradientLabel->setToolTip(gradientTip);
    m_labelColumn.add(m_gradientLabel);
    form->addRow(m_gradientLabel, m_gradientField);

    // --- The Angle (a linear gradient's direction: its dial beside its box) and the Center (a
    // linear gradient's middle, a radial one's centre): ordinary dials.
    DragNumberBox* angle = addValueRow(
        form, tr("Angle (°)"),
        tr("The way a linear gradient runs from color 1 to color 2: 0 is upward, 90 to the right, 180 downward. "
           "Drag round the dial, with Shift in steps of 15."),
        0.0, 360.0, 1.0, &LightingSettings::backdropGradientAngle);
    angle->setScrubSpan(180.0);
    m_angleDial = new AngleDial;
    m_angleDial->setToolTip(angle->toolTip());
    m_angleDial->setProperty("testId", QStringLiteral("environment.angledial")); // (the scripted `ui call … turnTo <degrees>`)
    m_angleDial->setAngle(m_settings.backdropGradientAngle);
    if (auto* field = qobject_cast<QHBoxLayout*>(m_dials.back().ui.field->layout())) {
        field->insertWidget(0, m_angleDial, 0);
    }
    connect(m_angleDial, &AngleDial::dragStarted, this, &EnvironmentPanel::beginSettingsEdit);
    connect(m_angleDial, &AngleDial::dragFinished, this, &EnvironmentPanel::commitSettingsEdit);
    connect(m_angleDial, &AngleDial::angleChanged, angle, [angle](double degrees) { angle->setValue(degrees); });
    connect(angle, &DragNumberBox::valueChanged, m_angleDial, [this](double degrees) {
        const QSignalBlocker blocker(m_angleDial);
        m_angleDial->setAngle(degrees);
    });
    addValueRow(form, tr("Center X (%)"),
                tr("A linear gradient's middle, or a radial gradient's centre: across the frame from its left edge (0) "
                   "to its right (100)."),
                0.0, 100.0, 1.0, &LightingSettings::backdropGradientCenterX)
        ->setOrigin(50.0);
    addValueRow(form, tr("Center Y (%)"),
                tr("A linear gradient's middle, or a radial gradient's centre: up the frame from its bottom edge (0) to "
                   "its top (100)."),
                0.0, 100.0, 1.0, &LightingSettings::backdropGradientCenterY)
        ->setOrigin(50.0);
}

void EnvironmentPanel::setBackdropFill(int fill) {
    fill = std::clamp(fill, 0, kBackdropFillCount - 1);
    beginSettingsEdit();
    m_settings.backdropColorFill = fill;
    pushSettings();
    commitSettingsEdit();
    syncBackdropColorUi();
    syncRowStates(); // (the gradient's rows show with a gradient)
}

void EnvironmentPanel::setGradientStops(double start, double end) {
    m_settings.backdropGradientStart = static_cast<float>(std::clamp(start, 0.0, 100.0));
    m_settings.backdropGradientEnd = static_cast<float>(std::clamp(end, 0.0, 100.0));
    pushSettings();
    syncBackdropColorUi(); // (the bar and the two boxes: whichever moved, the other follows)
}

void EnvironmentPanel::pickBackdropColor(int which) {
    if (which < 0 || which > 1) {
        return;
    }
    if (m_colorPick.isOpen()) {
        m_colorPick.raise();
        return;
    }
    beginSettingsEdit();
    // Cancel puts back exactly the LINEAR color that was there (the Cartoon tab's rule: linear →
    // display → the dialog → linear is not the identity, and the settings compare exactly).
    const glm::vec3 linearAtOpen = backdropColorOf(m_settings, which);
    const auto      apply = [this, which](const QColor& c) {
        if (!c.isValid()) {
            return;
        }
        setBackdropColorOf(m_settings, which, colorswatch::linearColor(c));
        pushSettings();
        syncBackdropColorUi();
    };
    const QString title = which == 0 ? (m_settings.backdropColorFill == kBackdropFillSolid ? tr("Backdrop Color")
                                                                                            : tr("Backdrop Color 1"))
                                     : tr("Backdrop Color 2");
    m_colorPick.open(this, title, colorswatch::displayColor(linearAtOpen), apply,
                     [this, which, linearAtOpen](colorswatch::ColorPick::Outcome outcome) {
                         if (outcome == colorswatch::ColorPick::Outcome::Cancelled) {
                             setBackdropColorOf(m_settings, which, linearAtOpen);
                             pushSettings();
                         }
                         // One undo entry for the whole pick; an abandoned one (an undo or a project
                         // landed under it) registers nothing: its bracket is dropped.
                         if (outcome == colorswatch::ColorPick::Outcome::Abandoned) {
                             m_edit.drop();
                         } else {
                             commitSettingsEdit();
                         }
                         syncBackdropColorUi();
                     });
}

void EnvironmentPanel::setBackdropColor1Rgb(int rgb) {
    beginSettingsEdit();
    setBackdropColorOf(m_settings, 0, colorswatch::linearColor(QColor::fromRgb(static_cast<QRgb>(rgb) | 0xff000000u)));
    pushSettings();
    commitSettingsEdit();
    syncBackdropColorUi();
}

void EnvironmentPanel::setBackdropColor2Rgb(int rgb) {
    beginSettingsEdit();
    setBackdropColorOf(m_settings, 1, colorswatch::linearColor(QColor::fromRgb(static_cast<QRgb>(rgb) | 0xff000000u)));
    pushSettings();
    commitSettingsEdit();
    syncBackdropColorUi();
}

void EnvironmentPanel::syncBackdropColorUi() {
    const bool solid = m_settings.backdropColorFill == kBackdropFillSolid;
    if (m_backdropFill != nullptr) {
        m_backdropFill->setCurrentIndex(std::clamp(m_settings.backdropColorFill, 0, kBackdropFillCount - 1)); // (silent)
    }
    QColor display[2];
    for (int which = 0; which < 2; ++which) {
        display[which] = colorswatch::displayColor(backdropColorOf(m_settings, which));
        if (m_colorSwatch[which] != nullptr) {
            colorswatch::setSwatchColor(m_colorSwatch[which], display[which], m_colorSwatch[which]->isEnabled());
        }
    }
    if (m_colorLabel[0] != nullptr) {
        m_colorLabel[0]->setText(solid ? tr("Color") : tr("Color 1")); // (one color is just "the color")
    }
    if (m_gradientBar != nullptr) {
        m_gradientBar->setColors(display[0], display[1]);
        m_gradientBar->setStops(m_settings.backdropGradientStart, m_settings.backdropGradientEnd);
    }
    for (int which = 0; which < 2; ++which) {
        if (m_stopBox[which] != nullptr) {
            const QSignalBlocker blocker(m_stopBox[which]);
            m_stopBox[which]->setValue(which == 0 ? m_settings.backdropGradientStart : m_settings.backdropGradientEnd);
        }
    }
    if (m_angleDial != nullptr) {
        const QSignalBlocker blocker(m_angleDial);
        m_angleDial->setAngle(m_settings.backdropGradientAngle);
    }
}

void EnvironmentPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // The tab's seven groups are seven forms: one label column for all of them, so the fields
    // start at one x (propertyrows::alignLabelColumn says why this waits for the first show).
    m_labelColumn.alignOnce();
}

void EnvironmentPanel::setBackdropMode(int mode) {
    mode = std::clamp(mode, 0, kBackdropModeCount - 1);
    beginSettingsEdit(); // one undo entry per change (no-op entry when already at this mode)
    m_settings.backdropMode = mode;
    // (The Image mode with no picture chosen shows none — the plain grey — until one is: the
    // user's word, 2026-12-13. It took the library's first picture until then.)
    syncBackdropModeUi();
    pushSettings();
    commitSettingsEdit();
    syncRowStates(); // (the backdrop's rows grey or hide with its mode)
}

void EnvironmentPanel::syncRowStates() {
    // A row that does NOTHING in the state shown is greyed, its value kept and shown — as the
    // other tabs grey a strength without its map: scrubbing Blur with the backdrop Off, or the
    // shadow's Softness with the shadows off, moved a number and nothing on screen.
    const bool backdrop = m_settings.backdropMode != kBackdropOff;
    const bool dome = m_settings.backdropMode == kBackdropDome;
    const bool image = m_settings.backdropMode == kBackdropImage;
    const bool color = m_settings.backdropMode == kBackdropColor;
    const bool gradient = color && m_settings.backdropColorFill != kBackdropFillSolid;
    const bool linear = color && m_settings.backdropColorFill == kBackdropFillLinear;
    const auto isImageRow = [](float LightingSettings::*m) {
        return m == &LightingSettings::backdropImageZoom || m == &LightingSettings::backdropImageOffsetX ||
               m == &LightingSettings::backdropImageOffsetY || m == &LightingSettings::backdropImageBrightness ||
               m == &LightingSettings::backdropImageContrast || m == &LightingSettings::backdropImageSaturation ||
               m == &LightingSettings::backdropImageBlur;
    };
    const auto isEnvironmentBackdropRow = [](float LightingSettings::*m) {
        return m == &LightingSettings::backdropBlur || m == &LightingSettings::backdropBrightness ||
               m == &LightingSettings::domeRadius;
    };
    // The Backdrop group shows ONE kind of rows: the picture's in the Image mode, the color's in
    // the Color mode, the environment's in the others (two Blur rows and two Brightness rows side
    // by side would ask which is which). Of the color's, a Solid fill shows the one color, a
    // gradient the second color, the gradient's bar and the Center, a linear one the Angle too.
    if (m_backdropForm != nullptr) {
        for (const DialRow& row : m_dials) {
            if (isImageRow(row.member)) {
                m_backdropForm->setRowVisible(row.ui.field, image);
            } else if (isEnvironmentBackdropRow(row.member)) {
                m_backdropForm->setRowVisible(row.ui.field, !image && !color);
            } else if (row.member == &LightingSettings::backdropGradientAngle) {
                m_backdropForm->setRowVisible(row.ui.field, linear);
            } else if (row.member == &LightingSettings::backdropGradientCenterX ||
                       row.member == &LightingSettings::backdropGradientCenterY) {
                m_backdropForm->setRowVisible(row.ui.field, gradient);
            }
        }
        if (m_backdropPicture != nullptr) {
            m_backdropForm->setRowVisible(m_backdropPicture->parentWidget(), image);
        }
        if (m_backdropFit != nullptr) {
            m_backdropForm->setRowVisible(m_backdropFit->parentWidget(), image);
        }
        if (m_fillField != nullptr) {
            m_backdropForm->setRowVisible(m_fillField, color);
        }
        if (m_colorField[0] != nullptr) {
            m_backdropForm->setRowVisible(m_colorField[0], color);
        }
        if (m_colorField[1] != nullptr) {
            m_backdropForm->setRowVisible(m_colorField[1], gradient);
        }
        if (m_gradientField != nullptr) {
            m_backdropForm->setRowVisible(m_gradientField, gradient);
        }
    }
    for (const DialRow& row : m_dials) {
        bool live = true;
        if (row.member == &LightingSettings::backdropBlur || row.member == &LightingSettings::backdropBrightness) {
            live = backdrop;
        } else if (row.member == &LightingSettings::domeRadius) {
            live = dome;
        } else if (row.member == &LightingSettings::shadowIntensity || row.member == &LightingSettings::shadowSoftness ||
                   row.member == &LightingSettings::shadowReach) {
            live = m_settings.shadowsEnabled;
        }
        propertyrows::setRowEnabled(row.ui, live);
    }
}

void EnvironmentPanel::syncBackdropModeUi() {
    if (m_backdropMode != nullptr) {
        // setCurrentIndex is silent (never re-fires currentChanged), so this can't loop.
        m_backdropMode->setCurrentIndex(std::clamp(m_settings.backdropMode, 0, kBackdropModeCount - 1));
    }
    if (m_backdropFit != nullptr) {
        m_backdropFit->setCurrentIndex(std::clamp(m_settings.backdropImageFit, 0, kBackdropFitCount - 1));
    }
}

void EnvironmentPanel::pushSettings() {
    if (m_viewport) {
        m_viewport->setLightingSettings(m_settings);
    }
}

void EnvironmentPanel::setEnvironmentFile(const QString& path) {
    if (!m_viewport || path.isEmpty()) {
        return;
    }
    // (The caption FIRST, as the selector's own pick sets it: a file the viewport cannot light
    // with is said back at once — environmentRestored — and must not be captioned over.)
    m_hdri->setCurrentPath(path); // the caption alone: the viewport bakes it below
    m_viewport->setEnvironment(path);
}

void EnvironmentPanel::resetToDefaults() {
    const LightingSettings defaults;
    if (m_colorPick.isOpen()) {
        m_colorPick.abandon(); // (what the dialog was opened on is being put back)
    }
    // One gesture, one undo entry: the depth counter folds the nested brackets (the checkboxes'
    // toggled handlers and setBackdropMode run their own begin/commit) into this outermost pair.
    beginSettingsEdit();
    // Setting the widgets (unblocked) fires each control's handler, which rebuilds m_settings from the
    // defaults and pushes — so the viewport lands back on the default look.
    for (const DialRow& row : m_dials) {
        row.ui.box->setValue(defaults.*row.member); // (a greyed row's too: setValue is the program's, not the user's)
    }
    for (const ToggleRow& row : m_toggles) {
        row.box->setChecked(defaults.*row.member);
    }
    setBackdropMode(defaults.backdropMode); // nested begin/commit — folds into this one gesture
    setBackdropFit(defaults.backdropImageFit); // (the picture itself stays chosen, as the HDRI does)
    // The Color mode's fill, colors and stops (the Angle and the Center are dials above).
    setBackdropFill(defaults.backdropColorFill);
    for (int which = 0; which < 2; ++which) {
        setBackdropColorOf(m_settings, which, backdropColorOf(defaults, which));
    }
    m_settings.backdropGradientStart = defaults.backdropGradientStart;
    m_settings.backdropGradientEnd = defaults.backdropGradientEnd;
    syncBackdropColorUi();
    pushSettings(); // covers the case where every widget was already at its default (no signals fired)
    commitSettingsEdit();
    syncRowStates();
}

void EnvironmentPanel::beginSettingsEdit() {
    m_edit.begin(current());
}

void EnvironmentPanel::commitSettingsEdit() {
    // (An unbalanced commit — which should not happen — never underflows the depth: EditBracket.)
    m_edit.commit(current(), [this](const EnvironmentEdit& preEdit) {
        if (m_viewport) {
            m_viewport->registerLightingUndo(preEdit.lighting, preEdit.backdropImage);
        }
    });
}

void EnvironmentPanel::applyRestoredSettings(const LightingSettings& settings) {
    // A RESTORE UNDER AN OPEN GESTURE IS NO PART OF THE GESTURE. This signal is not undo's alone:
    // a panorama picked a moment ago announces its auto-aimed key light through it when its bake
    // lands, hundreds of milliseconds later — by which time the user may be dragging Rotation or
    // Exposure. Left as it was, that scrub's undo entry held the key light's OLD aim, and Ctrl+Z
    // swung the key light and its shadow back to the previous panorama's sun under the new one.
    // So what the restore changed is carried into the open gesture's snapshot, dial by dial (the
    // tables below hold every member of LightingSettings): the entry then takes back the
    // gesture's own change and nothing else.
    if (EnvironmentEdit* open = m_edit.openSnapshot()) {
        LightingSettings* preEdit = &open->lighting;
        for (const LightingFloat& dial : kLightingFloats) {
            if (settings.*dial.member != m_settings.*dial.member) {
                preEdit->*dial.member = settings.*dial.member;
            }
        }
        for (const LightingSwitch& dial : kLightingSwitches) {
            if (settings.*dial.member != m_settings.*dial.member) {
                preEdit->*dial.member = settings.*dial.member;
            }
        }
        for (const LightingChoice& dial : kLightingChoices) {
            if (settings.*dial.member != m_settings.*dial.member) {
                preEdit->*dial.member = settings.*dial.member;
            }
        }
    }
    // A color dialog open on what is now replaced is closed (colorswatch.h: abandoned), unless
    // the restore leaves its color as it is (a panorama's auto-aimed key light landing under it).
    if (m_colorPick.isOpen() && (backdropColorOf(settings, 0) != backdropColorOf(m_settings, 0) ||
                                 backdropColorOf(settings, 1) != backdropColorOf(m_settings, 1))) {
        m_colorPick.abandon();
    }
    m_settings = settings;
    // Sync the widgets without firing their handlers: the viewport already applied these values,
    // and firing would re-enter the gesture machinery.
    for (const DialRow& row : m_dials) {
        const QSignalBlocker blocker(row.ui.box);
        row.ui.box->setValue(settings.*row.member);
    }
    for (const ToggleRow& row : m_toggles) {
        const QSignalBlocker blocker(row.box);
        row.box->setChecked(settings.*row.member);
    }
    syncBackdropModeUi(); // caption + check mark (never re-fires currentChanged)
    syncBackdropColorUi();
    syncRowStates();
}

void EnvironmentPanel::applyRestoredBackdrop(const QString& path) {
    // The open-gesture rule of applyRestoredSettings, for the picture: a change made under an
    // open gesture by something else is no part of it.
    if (EnvironmentEdit* open = m_edit.openSnapshot(); open != nullptr && path != m_backdropImage) {
        open->backdropImage = path;
    }
    m_backdropImage = path;
    showBackdropImage(path); // the field alone (chooses nothing)
}

} // namespace pose
