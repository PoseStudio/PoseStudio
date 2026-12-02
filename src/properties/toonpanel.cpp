// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonpanel.cpp
 * @brief Implementation of ToonPanel. See toonpanel.h.
 */

#include "toonpanel.h"

#include "dragnumberbox.h"
#include "menupickerbutton.h"
#include "propertyrows.h"
#include "shademode.h"
#include "viewportwidget.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cstddef>
#include <string>

namespace pose {

using colorswatch::displayColor;
using colorswatch::linearColor;

namespace {

/// The styles' names are Qt-free string literals (toonsettings.cpp); these are the same
/// literals where an extractor finds them (the viewport strip's rule for the picker tables).
/// A style added to kToonPresetNames is added here: the count is asserted.
const char* const kStyleNoops[] = {
    QT_TRANSLATE_NOOP("ToonPanel", "Anime"),        QT_TRANSLATE_NOOP("ToonPanel", "Classic Cel"),
    QT_TRANSLATE_NOOP("ToonPanel", "Soft Toon"),    QT_TRANSLATE_NOOP("ToonPanel", "Flat Color"),
    QT_TRANSLATE_NOOP("ToonPanel", "Comic Book"),   QT_TRANSLATE_NOOP("ToonPanel", "Ink Drawing"),
    QT_TRANSLATE_NOOP("ToonPanel", "Manga"),        QT_TRANSLATE_NOOP("ToonPanel", "Pencil Sketch"),
    QT_TRANSLATE_NOOP("ToonPanel", "Noir"),         QT_TRANSLATE_NOOP("ToonPanel", "Blueprint"),
    QT_TRANSLATE_NOOP("ToonPanel", "Pencil Drawing"),
};
static_assert(sizeof(kStyleNoops) / sizeof(kStyleNoops[0]) == kToonPresetCount,
              "a style of kToonPresetNames is missing from kStyleNoops (or the other way round)");

/// The last of the COLORED styles in kToonPresetNames (Comic Book): the style picker draws a
/// separator after it, before the drawing styles (Ink Drawing … Pencil Drawing).
constexpr int kLastColoredStyle = 4;
static_assert(kLastColoredStyle < kToonPresetCount - 1, "the style picker's separator stands between two styles");

/// The Shadow Pattern picker lists one entry a ToonPattern, in the enum's order (buildShadingGroup).
constexpr int kPatternEntries = 4;
static_assert(static_cast<int>(ToonPattern::Count) == kPatternEntries,
              "a ToonPattern was added or removed: the Shadow Pattern picker's entries must follow");

/// A field's value as its row shows it, and a row's value back in the field's own units.
double shown(const ToonSettings& settings, const ToonField& field) {
    return static_cast<double>(settings.*field.member) * static_cast<double>(field.display);
}
float stored(const ToonField& field, double value) {
    return std::clamp(static_cast<float>(value / static_cast<double>(field.display)), field.min, field.max);
}

} // namespace

ToonPanel::ToonPanel(ViewportWidget* viewport, QWidget* parent) : QWidget(parent), m_viewport(viewport) {
    setObjectName(QStringLiteral("ToonPanel"));
    if (m_viewport) {
        m_settings = m_viewport->toonSettings();
    }
    buildUi();
    refresh();
    if (m_viewport) {
        // An undo or redo, a project opened, File → New, a script: already applied in the
        // viewport — the controls follow.
        connect(m_viewport, &ViewportWidget::toonRestored, this, &ToonPanel::applyRestored);
    }
}

void ToonPanel::addRow(QFormLayout* form, const char* key, const QString& label, const QString& tip) {
    const ToonField* field = toonField(key);
    if (field == nullptr) {
        return; // (a key typed wrong: the row is simply not there — the tab's picture shows it)
    }
    const std::size_t index = static_cast<std::size_t>(field - kToonFields);
    const propertyrows::ScrubRow built = propertyrows::makeScrubRow(
        label, tip, static_cast<double>(field->min) * field->display, static_cast<double>(field->max) * field->display,
        field->step, field->decimals);
    Row& row = m_rows[index];
    row.field = field;
    row.ui = built;
    row.ui.form = form;
    m_labelColumn.add(row.ui.label);
    DragNumberBox* const box = row.ui.box;
    // THE STEP GRID STANDS ON ROUND NUMBERS. A scrub lands on origin + n × step, and a box's
    // origin is its minimum until set: the two line widths (from 0.25 px, in steps of 0.1) walked
    // 0.25, 0.35, 0.45 … and could never land on 1.8 — the default their restore button names —
    // nor on 1 or 2. Anchored at 0 they walk 0.3, 0.4 … 1.8. (0 is at or below every row's
    // minimum, so the bar's fill and the origin's mark are what they were.)
    box->setOrigin(0.0);
    if (field->wholeCount) {
        box->setFineStep(0.0); // a whole count (the tones)
    }
    box->setProperty("testId", QStringLiteral("toon.field")); // (the scripted `ui`: kToonFields' order, which is the build order)
    const double rest = shown(ToonSettings(), *field);
    row.ui.restore->setToolTip(tr("Back to %1").arg(rest, 0, 'f', field->decimals));
    // One undo entry per completed gesture (a scrub or a type-in): the box brackets the user's
    // changes with these two signals around its valueChanged stream.
    connect(box, &DragNumberBox::editingStarted, this, &ToonPanel::beginEdit);
    connect(box, &DragNumberBox::editingFinished, this, [this]() {
        commitEdit();
        refresh(); // (the style picker's caption follows what the scrub made)
    });
    connect(box, &DragNumberBox::valueChanged, this, [this, field](double value) {
        // (A value set outside the box's own bracket — the scripted test's `ui set` — is a
        // whole gesture of its own.)
        const bool bracketed = m_edit.open();
        if (!bracketed) {
            beginEdit();
        }
        m_settings.*field->member = stored(*field, value);
        pushSettings();
        if (!bracketed) {
            commitEdit();
            refresh();
        }
    });
    connect(row.ui.restore, &QToolButton::clicked, this, [this, field]() {
        edit([field](ToonSettings& s) { s.*field->member = ToonSettings().*field->member; });
    });
    form->addRow(row.ui.label, row.ui.field);
}

void ToonPanel::addColorRow(QFormLayout* form, const char* key, const QString& label, const QString& tip,
                            const QString& dialogTitle) {
    const ToonColor* color = toonColor(key);
    if (color == nullptr) {
        return;
    }
    const int index = static_cast<int>(color - kToonColors);
    ColorRow& row = m_colors[static_cast<std::size_t>(index)];
    row.color = color;
    row.title = dialogTitle.isEmpty() ? label : dialogTitle;
    row.label = new QLabel(label);
    row.label->setToolTip(tip);
    m_labelColumn.add(row.label);
    row.swatch = colorswatch::makeSwatch();
    row.swatch->setToolTip(tip);
    // (The scripted `ui click toon.color <n>` counts the swatches in the order they are BUILT —
    // shadow, line, iris, paper — which is not kToonColors' order: see m_colors.)
    row.swatch->setProperty("testId", QStringLiteral("toon.color"));
    connect(row.swatch, &QPushButton::clicked, this, [this, index]() { pickColor(index); });
    row.restore = propertyrows::makeRestoreButton();
    row.restore->setToolTip(tr("Back to the default color"));
    row.restore->setProperty("testId", QStringLiteral("toon.colorrestore")); // (in the swatches' build order)
    connect(row.restore, &QToolButton::clicked, this, [this, color]() {
        edit([color](ToonSettings& s) { s.*color->member = ToonSettings().*color->member; });
    });
    form->addRow(row.label, propertyrows::rowWithRestore(row.swatch, row.restore));
}

QCheckBox* ToonPanel::addSwitch(QFormLayout* form, const QString& label, const QString& tip, bool ToonSettings::*member,
                                const char* testId) {
    auto* box = new QCheckBox(label);
    box->setToolTip(tip);
    box->setProperty("testId", QString::fromLatin1(testId));
    connect(box, &QCheckBox::toggled, this, [this, member](bool on) { edit([member, on](ToonSettings& s) { s.*member = on; }); });
    form->addRow(box);
    return box;
}

void ToonPanel::buildUi() {
    const propertyrows::ScrollColumn tab = propertyrows::makeScrollColumn(this, QStringLiteral("ToonContent"), 12);
    m_scroll = tab.scroll;
    QVBoxLayout* col = tab.column;

    // Top to bottom, as the tab shows them. (The scalar rows must be BUILT in kToonFields' order:
    // the scripted `ui set toon.field <n>` counts them as built.)
    buildStyleGroup(col);
    buildShadingGroup(col);
    buildLinesGroup(col);
    buildEyesGroup(col);
    buildPaperGroup(col);
    buildFooter(col);

    col->addStretch(1);
    tab.finish();
}

void ToonPanel::buildStyleGroup(QVBoxLayout* col) {
    // --- Style: a starting point for everything below, and the two things one does with it ---
    QFormLayout* style = propertyrows::addGroup(col, tr("Cartoon"));
    m_style = new MenuPickerButton;
    propertyrows::stylePickerField(m_style);
    m_style->setToolTip(tr("A style sets the values of this tab at once: a starting point. Change one of them and "
                           "the style reads Custom. The Eyes group alone is left as it is and is no part of a style: "
                           "the color of a character's eyes is the character's."));
    m_style->setProperty("testId", QStringLiteral("toon.style"));
    QList<MenuPickerButton::Item> styles;
    for (int i = 0; i < kToonPresetCount; ++i) {
        // (colored styles first, then the drawing styles: a separator between the two groups)
        styles.push_back({QCoreApplication::translate("ToonPanel", kToonPresetNames[i]), i == kLastColoredStyle, QString()});
    }
    m_style->setItems(styles);
    connect(m_style, &MenuPickerButton::currentChanged, this, [this](int index) {
        edit([index](ToonSettings& s) { s = toonStyle(std::clamp(index, 0, kToonPresetCount - 1), s); });
    });
    auto* styleRestore = propertyrows::makeRestoreButton();
    styleRestore->setToolTip(tr("Back to the first style, the tab's defaults"));
    connect(styleRestore, &QToolButton::clicked, this, [this]() { edit([](ToonSettings& s) { s = toonStyle(0, s); }); });
    QWidget* styleField = propertyrows::rowWithRestore(m_style, styleRestore);
    style->addRow(tr("Style"), styleField);
    m_labelColumn.add(qobject_cast<QLabel*>(style->labelForField(styleField)));

    auto* actions = new QWidget;
    auto* actionRow = new QHBoxLayout(actions);
    actionRow->setContentsMargins(0, 0, 0, 0);
    actionRow->setSpacing(8);
    auto* show = new QPushButton(tr("Show in Viewport"));
    show->setObjectName(QStringLiteral("PropertyResetButton"));
    show->setToolTip(tr("Switches the viewport to the Cartoon Shaded mode: the live preview of everything on this tab"));
    show->setProperty("testId", QStringLiteral("toon.show"));
    connect(show, &QPushButton::clicked, this, [this]() {
        if (m_viewport) {
            m_viewport->setShadeMode(cartoonShadeMode());
        }
    });
    auto* render = new QPushButton(tr("Render"));
    render->setObjectName(QStringLiteral("PropertyResetButton"));
    render->setToolTip(tr("Renders the scene as a cartoon picture: the Render window, with its Cartoon engine"));
    render->setProperty("testId", QStringLiteral("toon.render"));
    connect(render, &QPushButton::clicked, this, &ToonPanel::renderRequested);
    actionRow->addWidget(show);
    actionRow->addWidget(render);
    actionRow->addStretch(1);
    style->addRow(actions);
}

void ToonPanel::buildShadingGroup(QVBoxLayout* col) {
    // --- Shading ---
    QFormLayout* shading = propertyrows::addGroup(col, tr("Shading"));
    addRow(shading, "cartoon", tr("Cartoon Level (%)"),
           tr("How far the picture goes from the realistic one. At 0 the surfaces keep their painted detail and the "
              "light falls off smoothly; rising, the textures are simplified into flat areas of color with sharp "
              "borders, the fine relief fades and the light hardens into its tones."));
    addRow(shading, "colorMerge", tr("Color Merge (%)"),
           tr("How different two colors of a texture must be to stay apart. Colors closer than that melt into one flat "
              "area; the border between colors further apart stays sharp. Low keeps fainter features — a blush, a "
              "freckle — as areas of their own; high keeps only the strong ones: brows, lips, a tattoo's ink."));
    addRow(shading, "saturation", tr("Saturation (%)"),
           tr("How vivid the colors are: 100 is as painted, above it more vivid. Below it the whole picture loses "
              "color — the surfaces, the lines' ink and the paper alike — down to a greyscale picture at 0."));
    addRow(shading, "boldFeatures", tr("Bold Features (%)"),
           tr("How boldly the dark features painted into a texture are drawn in — eyebrows, a lash line, a tattoo, a "
              "mole: what is clearly darker than the skin around it is made darker still. 0 leaves them as painted. "
              "Soft shading, a lip's or a cheek's, is not touched."));
    addRow(shading, "steps", tr("Tones"),
           tr("How many tones the light is cut into: 1 is flat color with no shading, 2 is light and shadow, more "
              "adds steps on the lit side"));
    addRow(shading, "shadowSize", tr("Shadow Size (%)"),
           tr("How much of a form is in shadow: 50 puts the border where the surface turns away from the light"));
    addRow(shading, "softness", tr("Edge Softness (%)"),
           tr("How wide the border between two tones is: 0 is a hard edge, as painted cels have"));
    addRow(shading, "shadowStrength", tr("Shadow Strength (%)"),
           tr("How far the shadow tone goes toward the Shadow Color: 0 is no shadow at all"));
    addColorRow(shading, "shadowTint", tr("Shadow Color"),
                tr("What a surface's own color is multiplied by in full shadow. A cool violet keeps skin alive "
                   "where a grey would dull it."));
    addRow(shading, "castShadows", tr("Cast Shadows (%)"),
           tr("The shadows one part throws on another — a chin on the neck, an arm on the body — from the key light "
              "(the Environment tab aims it)"));
    addRow(shading, "highlights", tr("Highlights (%)"), tr("The hard-edged highlight on glossy surfaces: hair, eyes, lips, metal"));
    addRow(shading, "rim", tr("Rim Light (%)"), tr("A light edge along the contour on the lit side"));
    m_pattern = new MenuPickerButton;
    propertyrows::stylePickerField(m_pattern);
    m_pattern->setToolTip(tr("How the shadow tone is drawn: as a flat tone, as printed dots, or as pen strokes — or the "
                             "whole picture in pencil: every tone as graphite strokes on the paper"));
    m_pattern->setProperty("testId", QStringLiteral("toon.pattern"));
    m_pattern->setItems({{tr("Solid")}, {tr("Halftone Dots")}, {tr("Hatching")}, {tr("Pencil")}}); // (kPatternEntries of them)
    connect(m_pattern, &MenuPickerButton::currentChanged, this, [this](int index) {
        edit([index](ToonSettings& s) { s.pattern = std::clamp(index, 0, static_cast<int>(ToonPattern::Count) - 1); });
    });
    auto* patternRestore = propertyrows::makeRestoreButton();
    patternRestore->setToolTip(tr("Back to Solid"));
    connect(patternRestore, &QToolButton::clicked, this,
            [this]() { edit([](ToonSettings& s) { s.pattern = ToonSettings().pattern; }); });
    QWidget* patternField = propertyrows::rowWithRestore(m_pattern, patternRestore);
    shading->addRow(tr("Shadow Pattern"), patternField);
    m_labelColumn.add(qobject_cast<QLabel*>(shading->labelForField(patternField)));
    addRow(shading, "patternScale", tr("Pattern Size (%)"), tr("How large the dots or the strokes are"));
    addRow(shading, "patternAngle", tr("Pattern Angle (°)"),
           tr("The way the strokes run (or a dot screen's rows), in degrees up from the horizontal"));
}

void ToonPanel::buildLinesGroup(QVBoxLayout* col) {
    // --- Lines ---
    QFormLayout* lines = propertyrows::addGroup(col, tr("Lines"));
    m_lines = addSwitch(lines, tr("Draw lines"), tr("Ink lines over the picture: outlines, creases and painted features"),
                        &ToonSettings::lines, "toon.lines");
    addRow(lines, "lineWidth", tr("Width (px)"),
           tr("How wide the lines are, in pixels of a picture 1080 pixels high: a render at any size keeps the "
              "viewport's proportions"));
    addColorRow(lines, "lineColor", tr("Color"), tr("The lines' ink"), tr("Line Color"));
    addRow(lines, "lineTint", tr("Surface Tint (%)"),
           tr("How far a line takes the color of the surface it outlines, darkened: 0 is the ink color everywhere, "
              "100 gives skin a brown line and a red dress a dark red one"));
    addRow(lines, "outline", tr("Outlines (%)"),
           tr("Lines where one surface stands in front of another or of the background: higher finds finer steps, "
              "0 draws none"));
    addRow(lines, "crease", tr("Creases (%)"), tr("Lines where a surface folds: higher finds gentler folds, 0 draws none"));
    addRow(lines, "textureLines", tr("Texture Lines (%)"),
           tr("Lines where a surface's painted color changes — brows, lips, a garment's print: higher finds fainter "
              "changes, 0 draws none"));
    addRow(lines, "featureLines", tr("Feature Lines (%)"),
           tr("The lines a drawing puts inside a figure's outline: round the eyes, along the mouth and the wing of the "
              "nose, in the folds of an ear, under a breast, at the navel, and round fainter painted features such as "
              "lips. Higher finds gentler folds and fainter features, 0 draws none."));
    addRow(lines, "featureWidth", tr("Feature Width (px)"),
           tr("How wide the feature lines are, in pixels of a picture 1080 pixels high — their own width, apart from "
              "the outline's"));
}

void ToonPanel::buildEyesGroup(QVBoxLayout* col) {
    // --- Eyes: the character's, not a style's (a style leaves them as they are) ---
    QFormLayout* eyes = propertyrows::addGroup(col, tr("Eyes"));
    m_iris = addSwitch(eyes, tr("Custom iris color"),
                       tr("Draws the irises in the color below, in place of the color their texture gives them — for an "
                          "eye whose own color comes out too pale, too dark or not at all, or simply another color. "
                          "Every character in the scene takes it."),
                       &ToonSettings::irisCustom, "toon.iris");
    addColorRow(eyes, "irisColor", tr("Iris Color"), tr("The color the irises are drawn in while Custom iris color is on"));
}

void ToonPanel::buildPaperGroup(QVBoxLayout* col) {
    // --- Paper & Glow ---
    QFormLayout* paper = propertyrows::addGroup(col, tr("Paper && Glow")); // && — a lone & becomes an accelerator underline
    addRow(paper, "fill", tr("Color Fill (%)"),
           tr("How much of the colors is kept: at 0 the surfaces are the paper's color and the picture is a line "
              "drawing, its shadows in the lines' ink"));
    addColorRow(paper, "paper", tr("Paper Color"), tr("The paper a drawing is made on"));
    m_paper = addSwitch(paper, tr("Paper background"),
                        tr("The background is the paper too. Off, it is the viewport's own (or, in a render, "
                           "transparent where the Render window asks for that)."),
                        &ToonSettings::paperBackground, "toon.paper");
    addRow(paper, "glow", tr("Glow (%)"), tr("A soft bloom around the brightest areas"));
}

void ToonPanel::buildFooter(QVBoxLayout* col) {
    auto* reset = new QPushButton(tr("Restore Defaults"));
    reset->setObjectName(QStringLiteral("PropertyResetButton"));
    reset->setProperty("testId", QStringLiteral("toon.reset"));
    connect(reset, &QPushButton::clicked, this, [this]() { edit([](ToonSettings& s) { s = ToonSettings(); }); });
    col->addWidget(reset, 0, Qt::AlignLeft);

    auto* hint = new QLabel(tr("The viewport's Cartoon Shaded mode shows these settings live, and a Cartoon render "
                               "draws the same picture at any size. The light is the Environment tab's key light "
                               "and the Lights tab's lights."));
    propertyrows::styleHint(hint);
    hint->setWordWrap(true);
    col->addWidget(hint);
}

void ToonPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // One label column over the tab's forms (propertyrows::alignLabelColumn says why at the first
    // show).
    m_labelColumn.alignOnce();
    applyScrollLever();
}

void ToonPanel::applyScrollLever() {
    // (A developer lever for the UI shot — the tab is taller than a window:
    // POSESTUDIO_CARTOON_SCROLL=<0..1> scrolls it that fraction of the way down, at the show and
    // after every refresh. The Materials tab's own lever, POSESTUDIO_MATERIALS_SCROLL, is its twin.)
    static const float fraction =
        qEnvironmentVariableIsSet("POSESTUDIO_CARTOON_SCROLL") ? qEnvironmentVariable("POSESTUDIO_CARTOON_SCROLL").toFloat() : -1.0f;
    if (fraction < 0.0f) {
        return;
    }
    propertyrows::scrollToFraction(m_scroll, fraction);
}

void ToonPanel::refresh() {
    {
        const QSignalBlocker blocker(m_style);
        const int preset = toonPresetOf(m_settings);
        if (preset >= 0) {
            m_style->setCurrentIndex(preset);
        } else {
            m_style->setDetachedCaption(tr("Custom"));
        }
    }
    {
        const QSignalBlocker b1(m_pattern), b2(m_lines), b3(m_paper), b4(m_iris);
        m_pattern->setCurrentIndex(std::clamp(m_settings.pattern, 0, static_cast<int>(ToonPattern::Count) - 1));
        m_lines->setChecked(m_settings.lines);
        m_paper->setChecked(m_settings.paperBackground);
        m_iris->setChecked(m_settings.irisCustom);
    }
    for (Row& row : m_rows) {
        if (row.ui.box == nullptr) {
            continue;
        }
        // What a switch above turns off is greyed, its value kept: the lines' rows with the
        // lines, the pattern's size with a solid shadow (ToonField::gate says which).
        propertyrows::setRowEnabled(row.ui, toonGateOpen(m_settings, row.field->gate));
        const QSignalBlocker blocker(row.ui.box);
        row.ui.box->setValue(shown(m_settings, *row.field));
    }
    for (int i = 0; i < kToonColorCount; ++i) {
        ColorRow& row = m_colors[static_cast<std::size_t>(i)];
        if (row.swatch == nullptr) {
            continue;
        }
        const bool live = toonGateOpen(m_settings, row.color->gate); // (the line color with the lines, the iris color with its switch)
        row.label->setEnabled(live);
        colorswatch::setSwatchColor(row.swatch, displayColor(m_settings.*row.color->member), live);
        row.swatch->setEnabled(live);
        // (The restore arrow with them: live on a greyed row, a click changed a value nobody
        // could see, registered an undo entry and marked the project changed.)
        row.restore->setEnabled(live);
    }
    applyScrollLever();
}

void ToonPanel::pushSettings() {
    if (m_viewport) {
        m_viewport->setToonSettings(m_settings);
    }
}

void ToonPanel::beginEdit() {
    m_edit.begin(m_settings);
}

void ToonPanel::commitEdit() {
    // (An unbalanced commit never underflows the depth: EditBracket.)
    m_edit.commit(m_settings, [this](const ToonSettings& preEdit) {
        if (m_viewport) {
            m_viewport->registerToonUndo(preEdit);
        }
    });
}

void ToonPanel::applyRestored(const ToonSettings& settings) {
    if (m_colorPick.isOpen()) {
        m_colorPick.abandon(); // what the dialog was opened on is no longer what the tab shows
    }
    // A restore under an open gesture (Ctrl+Z pressed in the middle of a scrub) is no part of
    // the gesture: what it changed goes into the gesture's snapshot, so that the scrub's own undo
    // entry does not take the restore back with it (the Environment tab's rule: editbracket.h).
    if (ToonSettings* preEdit = m_edit.openSnapshot()) {
        for (const ToonField& field : kToonFields) {
            if (settings.*field.member != m_settings.*field.member) {
                preEdit->*field.member = settings.*field.member;
            }
        }
        for (const ToonColor& color : kToonColors) {
            if (settings.*color.member != m_settings.*color.member) {
                preEdit->*color.member = settings.*color.member;
            }
        }
        if (settings.pattern != m_settings.pattern) {
            preEdit->pattern = settings.pattern;
        }
        if (settings.lines != m_settings.lines) {
            preEdit->lines = settings.lines;
        }
        if (settings.paperBackground != m_settings.paperBackground) {
            preEdit->paperBackground = settings.paperBackground;
        }
        if (settings.irisCustom != m_settings.irisCustom) {
            preEdit->irisCustom = settings.irisCustom;
        }
    }
    m_settings = settings;
    refresh();
}

void ToonPanel::pickColor(int index) {
    if (index < 0 || index >= kToonColorCount || m_colors[static_cast<std::size_t>(index)].color == nullptr) {
        return;
    }
    if (m_colorPick.isOpen()) {
        m_colorPick.raise();
        return;
    }
    const ColorRow& row = m_colors[static_cast<std::size_t>(index)];
    const ToonColor* color = row.color;
    beginEdit();
    // CANCEL PUTS BACK EXACTLY WHAT WAS THERE: the linear color itself, not the display color the
    // dialog was opened on taken back to linear — linear → sRGB → the dialog's 16 bits a channel
    // → linear is not the identity, the settings compare exactly, and a Cancel then registered an
    // undo entry, marked the project changed and turned the Style picker to "Custom".
    const glm::vec3 linearAtOpen = m_settings.*color->member;
    const QColor    atOpen = displayColor(linearAtOpen);
    // The color is judged on the scene, behind the dialog, while it changes (colorswatch.h).
    const auto apply = [this, color](const QColor& c) {
        if (!c.isValid()) {
            return;
        }
        m_settings.*color->member = linearColor(c);
        pushSettings();
        refresh();
    };
    m_colorPick.open(this, row.title, atOpen, apply, [this, color, linearAtOpen](colorswatch::ColorPick::Outcome outcome) {
        if (outcome == colorswatch::ColorPick::Outcome::Cancelled) {
            m_settings.*color->member = linearAtOpen; // Cancel: the color as it was when the dialog opened
            pushSettings();
        }
        // One undo entry for the whole pick. (An abandoned pick — an undo or a project landed
        // under it — registers nothing: m_settings was replaced, and its bracket is dropped.)
        if (outcome == colorswatch::ColorPick::Outcome::Abandoned) {
            m_edit.drop();
        } else {
            commitEdit();
        }
        refresh();
    });
}

} // namespace pose
