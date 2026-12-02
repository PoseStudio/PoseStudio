// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file environmentpanel.cpp
 * @brief Implementation of EnvironmentPanel. See environmentpanel.h.
 */

#include "environmentpanel.h"

#include "dragnumberbox.h"
#include "hdriselector.h"
#include "menupickerbutton.h"
#include "propertyrows.h"
#include "viewportwidget.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QLabel>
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
using propertyrows::addGroup;
using propertyrows::makeRestoreButton;
using propertyrows::rowWithRestore;

EnvironmentPanel::EnvironmentPanel(ViewportWidget* viewport, QWidget* parent)
    : QWidget(parent), m_viewport(viewport) {
    setObjectName(QStringLiteral("EnvironmentPanel"));
    buildUi();
    if (m_viewport) {
        // Undo/redo of a lighting edit applies renderer-side in the viewport; mirror it here so
        // the dials and checkboxes track the restored state.
        connect(m_viewport, &ViewportWidget::lightingRestored, this,
                &EnvironmentPanel::applyRestoredSettings);
        // A loaded project's panorama (File → Open): the caption follows it — setCurrentPath, not a
        // pick, so the selector does not ask the viewport to bake what it just baked.
        connect(m_viewport, &ViewportWidget::environmentRestored, this,
                [this](const QString& path) { m_hdri->setCurrentPath(path); });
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
        m_settings.*member = static_cast<float>(d);
        pushSettings();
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
    QFormLayout* env = addGroup(col, tr("Environment"));
    buildEnvironmentRow(env);
    addValueRow(env, tr("Rotation (°)"),
                tr("Turns the environment about the figure. In the PBR mode the key light turns with it, so the sun "
                   "stays where the backdrop shows it."),
                0.0, 360.0, 1.0, &LightingSettings::environmentRotationDeg);

    // --- Backdrop (the visible environment behind the figure; PBR mode only) ---
    QFormLayout* backdrop = addGroup(col, tr("Backdrop"));
    buildBackdropModeRow(backdrop);
    addValueRow(backdrop, tr("Blur"), tr("Defocuses the backdrop, in steps; 0 is sharp."), 0.0, 4.0, 0.05,
                &LightingSettings::backdropBlur);
    addValueRow(backdrop, tr("Brightness"),
                tr("The backdrop's own exposure — turn the background a stop down without darkening the figure."), 0.0, 2.0,
                0.01, &LightingSettings::backdropBrightness);
    addValueRow(backdrop, tr("Dome radius"),
                tr("The size of the dome in metres. Smaller domes bring the floor's features closer."), 2.0, 100.0, 0.5,
                &LightingSettings::domeRadius);

    // --- Exposure & Tone ---
    QFormLayout* tone = addGroup(col, tr("Exposure && Tone")); // && — a lone & becomes an accelerator underline
    addValueRow(tone, tr("Exposure"), tr("Overall brightness of the lit picture."), 0.0, 3.0, 0.01, &LightingSettings::exposure);
    addToggleRow(tone, tr("ACES filmic tonemap"),
                 tr("The filmic curve that keeps bright highlights from clipping. Off, colors are simply clamped."),
                 &LightingSettings::tonemap);

    // --- Image-Based Lighting ---
    QFormLayout* ibl = addGroup(col, tr("Image-Based Lighting"));
    addValueRow(ibl, tr("Diffuse"), tr("How much the environment's soft light fills the figure."), 0.0, 3.0, 0.01,
                &LightingSettings::diffuseIntensity);
    addValueRow(ibl, tr("Specular"), tr("How strongly the environment reflects in the surfaces."), 0.0, 2.0, 0.01,
                &LightingSettings::specularIntensity);
    addValueRow(ibl, tr("Ambient fill"), tr("A flat lift of the shadows."), 0.0, 1.0, 0.01, &LightingSettings::ambientFill);

    // --- Key Light ---
    QFormLayout* key = addGroup(col, tr("Key Light"));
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
    QFormLayout* shadow = addGroup(col, tr("Shadow"));
    addToggleRow(shadow, tr("Enable shadows"),
                 tr("The key light's shadow, both on the figure and on the floor. Off skips the shadow entirely."),
                 &LightingSettings::shadowsEnabled);
    addValueRow(shadow, tr("Intensity"), tr("How dark the shadow is."), 0.0, 1.0, 0.01, &LightingSettings::shadowIntensity);
    addValueRow(shadow, tr("Softness"), tr("How quickly the shadow blurs with distance from the contact point."), 0.0, 1.0, 0.01,
                &LightingSettings::shadowSoftness);
    addValueRow(shadow, tr("Reach"), tr("The distance in metres over which the floor shadow fades out."), 1.0, 25.0, 0.5,
                &LightingSettings::shadowReach);

    // --- Skin & Rim (PBR-mode accents) ---
    QFormLayout* accents = addGroup(col, tr("Skin && Rim"));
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
    connect(m_hdri, &HdriSelector::environmentChosen, this, [this](const QString& path) {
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
    m_backdropMode->setProperty("testId", QStringLiteral("environment.backdrop")); // (the scripted `ui pick`: 0 Off, 1 Environment, 2 Dome)
    // Entries in LightingSettings::backdropMode order (0 = Off, 1 = Environment, 2 = Dome); the
    // picker shows the one tooltip (Dome's) because an item carries it.
    m_backdropMode->setItems({
        {tr("Off")},
        {tr("Environment")},
        {tr("Dome"), false, tr("Ground-projected dome: the figure stands on the environment's floor")},
    });
    const QString modeTip = tr("What is drawn behind the figure in the PBR mode; the lighting is unaffected. Off keeps the "
                               "plain viewport grey. Environment shows the panorama all around, as an infinite sphere. Dome "
                               "projects the panorama's ground onto the floor, so the figure stands on the environment's "
                               "floor and its shadow falls on it.");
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

void EnvironmentPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // The tab's seven groups are seven forms: one label column for all of them, so the fields
    // start at one x (propertyrows::alignLabelColumn says why this waits for the first show).
    m_labelColumn.alignOnce();
}

void EnvironmentPanel::setBackdropMode(int mode) {
    mode = std::clamp(mode, 0, 2);
    beginSettingsEdit(); // one undo entry per change (no-op entry when already at this mode)
    m_settings.backdropMode = mode;
    syncBackdropModeUi();
    pushSettings();
    commitSettingsEdit();
    syncRowStates(); // (the backdrop's rows grey with its mode)
}

void EnvironmentPanel::syncRowStates() {
    // A row that does NOTHING in the state shown is greyed, its value kept and shown — as the
    // other tabs grey a strength without its map: scrubbing Blur with the backdrop Off, or the
    // shadow's Softness with the shadows off, moved a number and nothing on screen.
    const bool backdrop = m_settings.backdropMode != 0;
    const bool dome = m_settings.backdropMode == 2;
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
        m_backdropMode->setCurrentIndex(std::clamp(m_settings.backdropMode, 0, 2));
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
    pushSettings(); // covers the case where every widget was already at its default (no signals fired)
    commitSettingsEdit();
    syncRowStates();
}

void EnvironmentPanel::beginSettingsEdit() {
    m_edit.begin(m_settings);
}

void EnvironmentPanel::commitSettingsEdit() {
    // (An unbalanced commit — which should not happen — never underflows the depth: EditBracket.)
    m_edit.commit(m_settings, [this](const LightingSettings& preEdit) {
        if (m_viewport) {
            m_viewport->registerLightingUndo(preEdit);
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
    if (LightingSettings* preEdit = m_edit.openSnapshot()) {
        for (const DialRow& row : m_dials) {
            if (settings.*row.member != m_settings.*row.member) {
                preEdit->*row.member = settings.*row.member;
            }
        }
        for (const ToggleRow& row : m_toggles) {
            if (settings.*row.member != m_settings.*row.member) {
                preEdit->*row.member = settings.*row.member;
            }
        }
        if (settings.backdropMode != m_settings.backdropMode) {
            preEdit->backdropMode = settings.backdropMode;
        }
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
    syncRowStates();
}

} // namespace pose
