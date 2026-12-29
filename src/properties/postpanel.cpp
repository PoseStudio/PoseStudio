// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file postpanel.cpp
 * @brief Implementation of PostPanel. See postpanel.h.
 */

#include "postpanel.h"

#include "builtinlibrary.h"
#include "colorlut.h"
#include "constants.h"
#include "dragnumberbox.h"
#include "filedialogs.h"
#include "librarypaths.h"
#include "menupickerbutton.h"
#include "pathrules.h"
#include "preferencesmanager.h"
#include "propertyrows.h"
#include "runmode.h"
#include "viewportwidget.h"

#include <QAction>
#include <QCheckBox>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cstddef>

namespace pose {

using colorswatch::displayColor;
using colorswatch::linearColor;

namespace {

/// The groups open when nothing is stored: Color Adjustments and Lens Effects (bits 0 and 2).
constexpr int kDefaultFoldState = 0b000101;

/// A field's value as its row shows it, and a row's value back in the field's own units.
double shown(const PostSettings& settings, const PostField& field) {
    return static_cast<double>(settings.*field.member) * static_cast<double>(field.display);
}
float stored(const PostField& field, double value) {
    return std::clamp(static_cast<float>(value / static_cast<double>(field.display)), field.min, field.max);
}

/// The heading's menu button's picture: three sliders, drawn (no icon file to keep in step with
/// the theme).
QIcon slidersIcon() {
    const int   size = 16;
    const qreal ratio = 2.0; // (drawn at twice the size: crisp on a dense display, smoothed on a plain one)
    QPixmap     picture(static_cast<int>(size * ratio), static_cast<int>(size * ratio));
    picture.setDevicePixelRatio(ratio);
    picture.fill(Qt::transparent);
    QPainter p(&picture);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor ink(0xb8, 0xba, 0xbd);
    const qreal  knobAt[3] = {10.5, 5.0, 8.5};
    for (int line = 0; line < 3; ++line) {
        const qreal y = 3.5 + 4.5 * line;
        p.setPen(QPen(ink, 1.3, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(2.0, y), QPointF(14.0, y));
        p.setPen(QPen(ink, 1.3));
        p.setBrush(QColor(0x25, 0x26, 0x27));
        p.drawEllipse(QPointF(knobAt[line], y), 1.9, 1.9);
    }
    return QIcon(picture);
}

/// Whether two files hold the same bytes (LUT files: a few megabytes at most).
bool sameContent(const QString& a, const QString& b) {
    QFile first(a);
    QFile second(b);
    if (!first.open(QIODevice::ReadOnly) || !second.open(QIODevice::ReadOnly) || first.size() != second.size()) {
        return false;
    }
    return first.readAll() == second.readAll();
}

} // namespace

PostPanel::PostPanel(ViewportWidget* viewport, QWidget* parent) : QWidget(parent), m_viewport(viewport) {
    setObjectName(QStringLiteral("PostPanel"));
    setProperty("testId", QStringLiteral("post.panel"));
    if (m_viewport) {
        m_settings = m_viewport->postSettings();
    }
    m_foldState = PreferencesManager::instance().getValue(QLatin1String(Constants::PREF_POST_GROUPS_OPEN), kDefaultFoldState).toInt();
    buildUi();
    fillLuts();
    refresh();
    if (m_viewport) {
        // An undo or redo, a project opened, File → New, a script: already applied in the
        // viewport — the controls follow.
        connect(m_viewport, &ViewportWidget::postRestored, this, &PostPanel::applyRestored);
    }
}

// ---- Construction ----------------------------------------------------------------------------

void PostPanel::addRow(QFormLayout* form, const char* key, const QString& label, const QString& tip, const QString& suffix) {
    const PostField* field = postField(key);
    if (field == nullptr) {
        return; // (a key typed wrong: the row is simply not there — the tab's picture shows it)
    }
    const std::size_t            index = static_cast<std::size_t>(field - kPostFields);
    const propertyrows::ScrubRow built = propertyrows::makeScrubRow(
        label, tip, static_cast<double>(field->min) * field->display, static_cast<double>(field->max) * field->display,
        field->step, field->decimals);
    Row& row = m_rows[index];
    row.field = field;
    row.ui = built;
    row.ui.form = form;
    m_labelColumn.add(row.ui.label);
    DragNumberBox* const box = row.ui.box;
    // The step grid stands on round numbers (a box's origin is its minimum until set), and a
    // value that runs both ways from nothing — an exposure, a contrast, the distortion — fills
    // from 0.
    box->setOrigin(0.0);
    box->setSuffix(suffix);
    box->setProperty("testId", QStringLiteral("post.field")); // (the scripted `ui`: kPostFields' order, which is the build order)
    const double rest = shown(PostSettings(), *field);
    row.ui.restore->setToolTip(tr("Back to %1").arg(rest, 0, 'f', field->decimals));
    row.ui.restore->setProperty("testId", QStringLiteral("post.restore"));
    // One undo entry per completed gesture (a scrub or a type-in): the box brackets the user's
    // changes with these two signals around its valueChanged stream.
    connect(box, &DragNumberBox::editingStarted, this, &PostPanel::beginEdit);
    connect(box, &DragNumberBox::editingFinished, this, [this]() {
        commitEdit();
        refresh(); // (what a strength of nothing greys follows what the scrub made)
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
        edit([field](PostSettings& s) { s.*field->member = PostSettings().*field->member; });
    });
    form->addRow(row.ui.label, row.ui.field);
}

void PostPanel::addColorRow(QFormLayout* form, const char* key, const QString& label, const QString& tip) {
    const PostColor* color = postColor(key);
    if (color == nullptr) {
        return;
    }
    const int index = static_cast<int>(color - kPostColors);
    ColorRow& row = m_colors[static_cast<std::size_t>(index)];
    row.color = color;
    row.title = label;
    row.label = new QLabel(label);
    row.label->setToolTip(tip);
    m_labelColumn.add(row.label);
    row.swatch = colorswatch::makeSwatch();
    row.swatch->setToolTip(tip);
    row.swatch->setProperty("testId", QStringLiteral("post.color")); // (kPostColors' order, which is the build order)
    connect(row.swatch, &QPushButton::clicked, this, [this, index]() { pickColor(index); });
    row.restore = propertyrows::makeRestoreButton();
    row.restore->setToolTip(tr("Back to the default color"));
    row.restore->setProperty("testId", QStringLiteral("post.colorrestore"));
    connect(row.restore, &QToolButton::clicked, this, [this, color]() {
        edit([color](PostSettings& s) { s.*color->member = PostSettings().*color->member; });
    });
    form->addRow(row.label, propertyrows::rowWithRestore(row.swatch, row.restore));
}

QFormLayout* PostPanel::addGroup(QVBoxLayout* col, Group group, const QString& title) {
    const int                            index = static_cast<int>(group);
    const bool                           open = (m_foldState & (1 << index)) != 0;
    const propertyrows::CollapsibleGroup built = propertyrows::addCollapsibleGroup(col, title, open);
    m_headers[static_cast<std::size_t>(index)] = built.header;
    built.header->setProperty("testId", QStringLiteral("post.group")); // (in the groups' order: `ui click post.group <n>`)
    connect(built.header, &QToolButton::toggled, this, [this](bool) { storeFoldState(); });
    return built.form;
}

void PostPanel::buildUi() {
    const propertyrows::ScrollColumn tab = propertyrows::makeScrollColumn(this, QStringLiteral("PostContent"), 8);
    m_scroll = tab.scroll;
    QVBoxLayout* col = tab.column;

    // Top to bottom, as the tab shows them. (The number rows must be BUILT in kPostFields' order
    // and the swatches in kPostColors': the scripted `ui` counts them as built.)
    buildHeading(col);
    buildColorGroup(col);
    buildGradingGroup(col);
    buildLensGroup(col);
    buildBloomGroup(col);
    buildEnhanceGroup(col);
    buildGrainGroup(col);

    auto* reset = new QPushButton(tr("Restore Defaults"));
    reset->setObjectName(QStringLiteral("PropertyResetButton"));
    reset->setProperty("testId", QStringLiteral("post.reset"));
    reset->setToolTip(tr("Every setting of this tab back as it was made: no adjustment, no LUT, no lens effect, the "
                         "usual bloom, no grain"));
    connect(reset, &QPushButton::clicked, this, [this]() { edit([](PostSettings& s) { s = PostSettings(); }); });
    col->addSpacing(4);
    col->addWidget(reset, 0, Qt::AlignLeft);

    col->addStretch(1);
    tab.finish();
}

void PostPanel::buildHeading(QVBoxLayout* col) {
    auto* row = new QHBoxLayout;
    row->setContentsMargins(2, 0, 0, 0);
    auto* heading = new QLabel(tr("Post Processing"));
    heading->setObjectName(QStringLiteral("PostHeading"));
    row->addWidget(heading, 1);

    auto* button = new QToolButton;
    button->setObjectName(QStringLiteral("PostMenuButton"));
    button->setIcon(slidersIcon());
    button->setIconSize(QSize(16, 16));
    button->setAutoRaise(true);
    button->setCursor(Qt::PointingHandCursor);
    button->setPopupMode(QToolButton::InstantPopup);
    button->setToolTip(tr("Open or fold every group, or put every setting back"));
    button->setProperty("testId", QStringLiteral("post.menu"));
    auto* menu = new QMenu(button);
    connect(menu->addAction(tr("Expand All")), &QAction::triggered, this, &PostPanel::expandAll);
    connect(menu->addAction(tr("Collapse All")), &QAction::triggered, this, &PostPanel::collapseAll);
    menu->addSeparator();
    connect(menu->addAction(tr("Restore Defaults")), &QAction::triggered, this,
            [this]() { edit([](PostSettings& s) { s = PostSettings(); }); });
    button->setMenu(menu);
    row->addWidget(button, 0);
    col->addLayout(row);
}

void PostPanel::buildColorGroup(QVBoxLayout* col) {
    QFormLayout* form = addGroup(col, Group::Color, tr("Color Adjustments"));
    addRow(form, "exposure", tr("Exposure"),
           tr("The whole picture's exposure, in stops: +1 doubles its light, -1 halves it. Applied to the picture's "
              "light before the tone map, as a camera's exposure is."),
           tr(" EV"));
    addRow(form, "brightness", tr("Brightness"),
           tr("How bright the picture looks: the middle tones lifted or lowered, with black and white where they are"));
    addRow(form, "contrast", tr("Contrast"),
           tr("The difference between the light and the dark tones, about the middle grey: higher is punchier, lower "
              "flatter"));
    addRow(form, "highlights", tr("Highlights"), tr("The bright regions alone, lifted or brought down"));
    addRow(form, "shadows", tr("Shadows"), tr("The dark regions alone, opened up or deepened"));
    addRow(form, "whites", tr("Whites"),
           tr("The brightest tonal range: where the picture turns white. Higher clips more of it to white, lower "
              "keeps it under"));
    addRow(form, "blacks", tr("Blacks"),
           tr("The darkest tonal range: where the picture turns black. Lower sinks more of it into black, higher "
              "lifts it off"));
    addRow(form, "saturation", tr("Saturation"),
           tr("How strong every color is, in percent: 0 is a black-and-white picture, 100 the picture as it is"));
    addRow(form, "vibrance", tr("Vibrance"),
           tr("Strengthens the colors that are weak and leaves the strong ones — skin stays skin where Saturation "
              "would turn it orange. Negative mutes the weak colors first."));
    addRow(form, "hue", tr("Hue"), tr("Every color turned round the color wheel, in degrees"), QString(QChar(0x00B0)));
}

void PostPanel::buildGradingGroup(QVBoxLayout* col) {
    QFormLayout* form = addGroup(col, Group::Grading, tr("Color Grading"));

    // The color LUT: the tables of the two libraries' LUTs folders, and Import LUT… under them.
    m_lut = new MenuPickerButton;
    propertyrows::stylePickerField(m_lut);
    const QString lutTip = tr("A color grading table (a .cube file) the finished picture's colors are looked up in: a "
                              "film look, a tint, a black-and-white conversion. The list shows the tables in the "
                              "LUTs folders of the built-in library and of your own.");
    m_lut->setToolTip(lutTip);
    m_lut->setProperty("testId", QStringLiteral("post.lut"));
    m_lut->pickerMenu()->setToolTipsVisible(true);
    auto* import = new QAction(tr("Import LUT…"), m_lut);
    connect(import, &QAction::triggered, this, &PostPanel::importLutWithDialog);
    auto* open = new QAction(tr("Open LUTs Folder"), m_lut);
    connect(open, &QAction::triggered, this, &PostPanel::openLutFolder);
    m_lut->setTrailingActions({import, open});
    // (The folders are read again each time the list opens: a table copied in while the
    // application runs is there.)
    connect(m_lut->pickerMenu(), &QMenu::aboutToShow, this, &PostPanel::fillLuts);
    m_lut->pickerMenu()->setProperty("uishot", QStringLiteral("lutmenu")); // (the scripted `uishot` saves the list as <name>_lutmenu.png)
    connect(m_lut, &MenuPickerButton::currentChanged, this, [this](int index) {
        if (index < 0 || index >= m_lutPaths.size()) {
            return;
        }
        const std::string path = m_lutPaths[index].toStdString();
        edit([&path](PostSettings& s) { s.lutPath = path; });
    });
    m_lutRestore = propertyrows::makeRestoreButton();
    m_lutRestore->setToolTip(tr("Back to None"));
    m_lutRestore->setProperty("testId", QStringLiteral("post.lutrestore"));
    connect(m_lutRestore, &QToolButton::clicked, this, [this]() { edit([](PostSettings& s) { s.lutPath.clear(); }); });
    QWidget* lutField = propertyrows::rowWithRestore(m_lut, m_lutRestore);
    form->addRow(tr("Color LUT"), lutField);
    if (auto* label = qobject_cast<QLabel*>(form->labelForField(lutField))) {
        label->setToolTip(lutTip);
        m_labelColumn.add(label);
    }

    addRow(form, "lutStrength", tr("LUT Strength"), tr("How much of the LUT's look the picture takes, in percent"));
    addColorRow(form, "shadowTint", tr("Shadow Tint"),
                tr("A color added to the picture's shadows. White (or any grey) adds none."));
    addColorRow(form, "midtoneTint", tr("Midtone Tint"),
                tr("A color added to the picture's middle tones. White (or any grey) adds none."));
    addColorRow(form, "highlightTint", tr("Highlight Tint"),
                tr("A color added to the picture's highlights. White (or any grey) adds none."));
}

void PostPanel::buildLensGroup(QVBoxLayout* col) {
    QFormLayout* form = addGroup(col, Group::Lens, tr("Lens Effects"));
    addRow(form, "distortion", tr("Lens Distortion"),
           tr("The lens bending straight lines, in percent: positive is barrel distortion (the middle swells, as through "
              "a wide lens), negative pincushion (the corners are drawn out, as through a long one)"));
    addRow(form, "chromaticAberration", tr("Chromatic Aberration"),
           tr("The lens splitting colors: red and blue fringes along edges, growing toward the picture's corners"));
    addRow(form, "vignetteStrength", tr("Vignette Strength"), tr("How dark the picture's corners go"));
    addRow(form, "vignetteRadius", tr("Vignette Radius"),
           tr("How far from the middle the darkening sets in, as a share of the way to the corners"));
    addRow(form, "vignetteSoftness", tr("Vignette Softness"),
           tr("How gradually it darkens: low is a hard edge, high a falloff that begins near the middle"));
    addRow(form, "lensSoftness", tr("Lens Softness"),
           tr("A soft-focus lens: a glow laid over the sharp picture, as through a diffusion filter"));
    addRow(form, "lensFlare", tr("Lens Flare"),
           tr("Ghosts and a halo from the brightest lights in the picture, mirrored through its middle. It shows only "
              "where something in the picture is brighter than lit skin: a lamp or the sun in the backdrop, a glowing "
              "material, a strong highlight."));
}

void PostPanel::buildBloomGroup(QVBoxLayout* col) {
    QFormLayout* form = addGroup(col, Group::Bloom, tr("Bloom && Glare"));
    addRow(form, "bloomStrength", tr("Bloom Strength"),
           tr("How much the brightest parts of the scene glow into what is around them, in percent. 35 is the soft "
              "glow the photoreal viewport has always had; 0 is none. The Cartoon renderer has a Glow of its own "
              "instead, on the Cartoon tab."));
    addRow(form, "bloomRadius", tr("Bloom Radius"), tr("How far the glow spreads, in percent of its usual width"));
    addRow(form, "bloomThreshold", tr("Bloom Threshold"),
           tr("How bright a part of the picture must be to glow, in percent of white: at 100 only what is brighter "
              "than white does (highlights, lamps, a bright sky); lower, more of the picture glows"));
    addRow(form, "bloomSoftness", tr("Bloom Softness"),
           tr("How gradually a part of the picture begins to glow as it passes the threshold: low, only what is "
              "clearly over it glows, with a hard onset; high, the glow comes in gently from just over it"));
    addColorRow(form, "bloomTint", tr("Bloom Tint"), tr("The color the glow is tinted with. White leaves it the light's own."));
    addRow(form, "halationStrength", tr("Halation Strength"),
           tr("The warm glow film shows round bright lights — light scattered back through the film's layers. In "
              "percent; 0 is none. It follows the Bloom Threshold and Softness for what is bright."));
    addRow(form, "halationRadius", tr("Halation Radius"), tr("How far the halation spreads, in percent of the bloom's usual width"));
    addColorRow(form, "halationTint", tr("Halation Tint"), tr("The halation's color: film's is an orange red"));
}

void PostPanel::buildEnhanceGroup(QVBoxLayout* col) {
    QFormLayout* form = addGroup(col, Group::Enhance, tr("Image Enhancement"));
    addRow(form, "sharpness", tr("Sharpness"), tr("Crisper edges and finer detail, in percent"));
    addRow(form, "sharpenRadius", tr("Sharpening Radius"),
           tr("How wide the edges are that Sharpness works on, in pixels of a picture 1080 pixels high: small for fine "
              "detail, larger for a bolder edge"));
    addRow(form, "clarity", tr("Clarity"),
           tr("Local contrast in the middle tones: positive gives shapes more presence, negative a soft, smooth look"));
    addRow(form, "texture", tr("Texture"),
           tr("Fine detail — skin, fabric, hair — brought out (positive) or smoothed (negative), without touching the "
              "larger shapes"));
    addRow(form, "dehaze", tr("Dehaze"),
           tr("Positive cuts through haze: deeper darks and stronger colors where the picture is veiled. Negative "
              "lays a haze over it."));
}

void PostPanel::buildGrainGroup(QVBoxLayout* col) {
    QFormLayout* form = addGroup(col, Group::Grain, tr("Film Grain"));
    addRow(form, "filmGrain", tr("Film Grain"), tr("The grain of photographic film over the picture, in percent"));
    addRow(form, "grainSize", tr("Grain Size"),
           tr("How coarse the grain is, in pixels of a picture 1080 pixels high (so a larger render has the same "
              "grain, picture for picture)"));
    addRow(form, "grainRoughness", tr("Grain Roughness"),
           tr("The grain's character: low is a fine, even grain with a few strong specks, high a rough grain in which "
              "every speck is strong. 50 is the usual grain."));
    m_coloredGrain = new QCheckBox(tr("Colored Grain"));
    m_coloredGrain->setToolTip(tr("Grain of its own in each of red, green and blue — color film's speckle — where the "
                                  "usual grain only lightens and darkens"));
    m_coloredGrain->setProperty("testId", QStringLiteral("post.coloredgrain"));
    connect(m_coloredGrain, &QCheckBox::toggled, this, [this](bool on) { edit([on](PostSettings& s) { s.coloredGrain = on; }); });
    form->addRow(m_coloredGrain);
}

// ---- The groups' fold ------------------------------------------------------------------------

void PostPanel::storeFoldState() {
    int state = 0;
    for (int i = 0; i < kGroupCount; ++i) {
        if (m_headers[static_cast<std::size_t>(i)] != nullptr && m_headers[static_cast<std::size_t>(i)]->isChecked()) {
            state |= 1 << i;
        }
    }
    if (state != m_foldState) {
        m_foldState = state;
        PreferencesManager::instance().setValue(QLatin1String(Constants::PREF_POST_GROUPS_OPEN), state);
    }
}

void PostPanel::expandAll() {
    for (QToolButton* header : m_headers) {
        if (header != nullptr) {
            header->setChecked(true);
        }
    }
}

void PostPanel::collapseAll() {
    for (QToolButton* header : m_headers) {
        if (header != nullptr) {
            header->setChecked(false);
        }
    }
}

// ---- The color LUT ---------------------------------------------------------------------------

void PostPanel::fillLuts() {
    if (m_lut == nullptr) {
        return;
    }
    QList<MenuPickerButton::Item> items;
    m_lutPaths.clear();
    MenuPickerButton::Item none{tr("None")};
    none.separatorAfter = true;
    items.append(none);
    m_lutPaths.append(QString());

    const QList<LibraryPaths::HdriEntry> entries = LibraryPaths::lutEntries();
    for (qsizetype i = 0; i < entries.size(); ++i) {
        MenuPickerButton::Item item{entries[i].name};
        item.toolTip = QDir::toNativeSeparators(entries[i].path);
        item.separatorAfter = i + 1 < entries.size() && entries[i + 1].category != entries[i].category; // (a rule between the folders)
        items.append(item);
        m_lutPaths.append(entries[i].path);
    }

    // The chosen table: one of the list's, or a file that lies elsewhere (a project's, a
    // script's) — listed under its own name, and said to be missing where it is.
    const QString chosen = QString::fromStdString(m_settings.lutPath);
    int           index = 0;
    if (!chosen.isEmpty()) {
        index = -1;
        for (qsizetype i = 1; i < m_lutPaths.size(); ++i) {
            if (PathRules::samePath(m_lutPaths[i], chosen)) {
                index = static_cast<int>(i);
                break;
            }
        }
        if (index < 0) {
            if (!items.isEmpty()) {
                items.last().separatorAfter = true;
            }
            const QFileInfo                info(chosen);
            const bool                     readable = colorLutFor(m_settings.lutPath) != nullptr;
            MenuPickerButton::Item         item{readable ? info.completeBaseName() : tr("%1 (not found)").arg(info.completeBaseName())};
            item.toolTip = QDir::toNativeSeparators(chosen);
            items.append(item);
            m_lutPaths.append(chosen);
            index = static_cast<int>(m_lutPaths.size()) - 1;
        }
    }
    m_lut->setItems(items);
    m_lut->setCurrentIndex(index);
}

void PostPanel::importLutWithDialog() {
    const QString file = FileDialogs::openFileName(this, tr("Import Color LUT"), Constants::PREF_LAST_LUT_DIR,
                                                   tr("Color LUTs (*.cube);;All files (*)"));
    if (!file.isEmpty()) {
        importLut(file);
    }
}

void PostPanel::importLut(const QString& file) {
    std::string error;
    if (colorLutFor(file.toStdString(), &error) == nullptr) {
        qWarning().noquote() << "[post] not a color LUT:" << file << "-" << QString::fromStdString(error);
        if (!RunMode::isolated()) {
            QMessageBox::warning(this, tr("LUT Not Imported"),
                                 tr("%1 could not be read as a color LUT (.cube).\n\n%2")
                                     .arg(QFileInfo(file).fileName(), QString::fromStdString(error)));
        }
        return;
    }
    // A table from elsewhere is COPIED into the user library's LUTs folder, so that the list
    // has it from now on and the scene does not depend on a download folder. Not one that lies
    // in a library's folder already, and never in an isolated run (which writes nothing of the
    // user's): those are chosen where they are.
    QString path = file;
    const bool inLibrary = PathRules::isOrUnder(file, LibraryPaths::lutDirectory()) || PathRules::isOrUnder(file, BuiltInLibrary::lutDirectory());
    if (!inLibrary && !RunMode::isolated()) {
        const QDir      folder(LibraryPaths::ensureLutDirectory());
        const QFileInfo source(file);
        QString         target = folder.filePath(source.fileName());
        // (A file of that name with other content is kept: the copy takes the next free name.)
        for (int n = 2; QFileInfo::exists(target) && !sameContent(file, target); ++n) {
            target = folder.filePath(QStringLiteral("%1 %2.%3").arg(source.completeBaseName()).arg(n).arg(source.suffix()));
        }
        if (QFileInfo::exists(target) || QFile::copy(file, target)) {
            path = target;
        } else {
            qWarning().noquote() << "[post] the LUT could not be copied into" << folder.path() << "- used where it is";
        }
    }
    const std::string chosen = path.toStdString();
    edit([&chosen](PostSettings& s) { s.lutPath = chosen; });
    fillLuts();
}

void PostPanel::openLutFolder() {
    if (RunMode::isolated()) {
        qInfo().noquote() << "[post] the LUTs folder:" << LibraryPaths::lutDirectory();
        return; // (a scripted run opens no window of the system's)
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(LibraryPaths::ensureLutDirectory()));
}

// ---- The colors ------------------------------------------------------------------------------

void PostPanel::pickColor(int index) {
    if (index < 0 || index >= kPostColorCount || m_colors[static_cast<std::size_t>(index)].color == nullptr) {
        return;
    }
    if (m_colorPick.isOpen()) {
        m_colorPick.raise();
        return;
    }
    const ColorRow&  row = m_colors[static_cast<std::size_t>(index)];
    const PostColor* color = row.color;
    beginEdit();
    // CANCEL PUTS BACK EXACTLY WHAT WAS THERE: the linear color itself, not the display color the
    // dialog was opened on taken back to linear (which is not the identity, and would register
    // an undo entry and mark the project changed for a pick that was cancelled).
    const glm::vec3 linearAtOpen = m_settings.*color->member;
    const auto      apply = [this, color](const QColor& c) {
        if (!c.isValid()) {
            return;
        }
        m_settings.*color->member = linearColor(c);
        pushSettings();
        refresh();
    };
    m_colorPick.open(this, row.title, displayColor(linearAtOpen), apply,
                     [this, color, linearAtOpen](colorswatch::ColorPick::Outcome outcome) {
                         if (outcome == colorswatch::ColorPick::Outcome::Cancelled) {
                             m_settings.*color->member = linearAtOpen;
                             pushSettings();
                         }
                         // One undo entry for the whole pick. (An abandoned pick — an undo or a
                         // project landed under it — registers nothing: its bracket is dropped.)
                         if (outcome == colorswatch::ColorPick::Outcome::Abandoned) {
                             m_edit.drop();
                         } else {
                             commitEdit();
                         }
                         refresh();
                     });
}

void PostPanel::setColorRgb(int packed) {
    const int index = (packed >> 24) & 0xff;
    if (index < 0 || index >= kPostColorCount || m_colors[static_cast<std::size_t>(index)].color == nullptr) {
        return;
    }
    const PostColor* color = m_colors[static_cast<std::size_t>(index)].color;
    const QColor     picked((packed >> 16) & 0xff, (packed >> 8) & 0xff, packed & 0xff);
    edit([color, picked](PostSettings& s) { s.*color->member = linearColor(picked); });
}

// ---- The mirror ------------------------------------------------------------------------------

void PostPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // One label column over the tab's forms (propertyrows::alignLabelColumn says why at the first
    // show).
    m_labelColumn.alignOnce();
    applyScrollLever();
}

void PostPanel::applyScrollLever() {
    // (A developer lever for the UI shot — the tab is taller than a window: POSESTUDIO_POST_SCROLL
    // =<0..1> scrolls it that fraction of the way down, at the show and after every refresh. The
    // Cartoon tab's POSESTUDIO_CARTOON_SCROLL is its twin.)
    static const float fraction =
        qEnvironmentVariableIsSet("POSESTUDIO_POST_SCROLL") ? qEnvironmentVariable("POSESTUDIO_POST_SCROLL").toFloat() : -1.0f;
    if (fraction < 0.0f) {
        return;
    }
    propertyrows::scrollToFraction(m_scroll, fraction);
}

void PostPanel::refresh() {
    for (Row& row : m_rows) {
        if (row.ui.box == nullptr) {
            continue;
        }
        const QSignalBlocker blocker(row.ui.box);
        row.ui.box->setValue(shown(m_settings, *row.field));
    }

    // What has no say is greyed, its value kept: a vignette's shape without a vignette, a glow's
    // without it, a LUT's strength without a LUT, the grain's character without grain.
    const auto gate = [this](const char* key, bool live) {
        const PostField* field = postField(key);
        if (field != nullptr && m_rows[static_cast<std::size_t>(field - kPostFields)].ui.box != nullptr) {
            propertyrows::setRowEnabled(m_rows[static_cast<std::size_t>(field - kPostFields)].ui, live);
        }
    };
    const bool vignette = m_settings.vignetteStrength > 0.0f;
    const bool bloom = m_settings.bloomStrength > 0.0f;
    const bool halation = m_settings.halationStrength > 0.0f;
    const bool grain = m_settings.filmGrain > 0.0f;
    gate("lutStrength", !m_settings.lutPath.empty());
    gate("vignetteRadius", vignette);
    gate("vignetteSoftness", vignette);
    gate("bloomRadius", bloom);
    gate("bloomThreshold", bloom || halation); // (the halation's "bright" is the bloom's)
    gate("bloomSoftness", bloom || halation);
    gate("halationRadius", halation);
    gate("sharpenRadius", m_settings.sharpness > 0.0f);
    gate("grainSize", grain);
    gate("grainRoughness", grain);

    const auto colorLive = [&](const PostColor& color) {
        if (color.member == &PostSettings::bloomTint) {
            return bloom;
        }
        if (color.member == &PostSettings::halationTint) {
            return halation;
        }
        return true;
    };
    for (ColorRow& row : m_colors) {
        if (row.swatch == nullptr) {
            continue;
        }
        const bool live = colorLive(*row.color);
        colorswatch::setSwatchColor(row.swatch, displayColor(m_settings.*row.color->member), live);
        row.swatch->setEnabled(live);
        row.label->setEnabled(live);
        row.restore->setEnabled(live);
    }

    if (m_coloredGrain != nullptr) {
        const QSignalBlocker blocker(m_coloredGrain);
        m_coloredGrain->setChecked(m_settings.coloredGrain);
        m_coloredGrain->setEnabled(grain);
    }

    // The LUT list's mark. (A table the list does not have yet — a project's, a script's, an
    // undo's — is put into it: fillLuts.)
    if (m_lut != nullptr) {
        const QString chosen = QString::fromStdString(m_settings.lutPath);
        int           index = chosen.isEmpty() ? 0 : -1;
        for (qsizetype i = 1; index < 0 && i < m_lutPaths.size(); ++i) {
            if (PathRules::samePath(m_lutPaths[i], chosen)) {
                index = static_cast<int>(i);
            }
        }
        if (index < 0) {
            fillLuts();
        } else if (m_lut->currentIndex() != index) {
            m_lut->setCurrentIndex(index);
        }
        m_lutRestore->setEnabled(!chosen.isEmpty());
    }
    applyScrollLever();
}

void PostPanel::pushSettings() {
    if (m_viewport) {
        m_viewport->setPostSettings(m_settings);
    }
}

void PostPanel::beginEdit() {
    m_edit.begin(m_settings);
}

void PostPanel::commitEdit() {
    // (An unbalanced commit never underflows the depth: EditBracket.)
    m_edit.commit(m_settings, [this](const PostSettings& preEdit) {
        if (m_viewport) {
            m_viewport->registerPostUndo(preEdit);
        }
    });
}

void PostPanel::applyRestored(const PostSettings& settings) {
    if (m_colorPick.isOpen()) {
        m_colorPick.abandon(); // what the dialog was opened on is no longer what the tab shows
    }
    // A restore under an open gesture (Ctrl+Z pressed in the middle of a scrub) is no part of
    // the gesture: what it changed goes into the gesture's snapshot, so that the scrub's own undo
    // entry does not take the restore back with it (the Environment tab's rule: editbracket.h).
    if (PostSettings* preEdit = m_edit.openSnapshot()) {
        for (const PostField& field : kPostFields) {
            if (settings.*field.member != m_settings.*field.member) {
                preEdit->*field.member = settings.*field.member;
            }
        }
        for (const PostColor& color : kPostColors) {
            if (settings.*color.member != m_settings.*color.member) {
                preEdit->*color.member = settings.*color.member;
            }
        }
        if (settings.coloredGrain != m_settings.coloredGrain) {
            preEdit->coloredGrain = settings.coloredGrain;
        }
        if (settings.lutPath != m_settings.lutPath) {
            preEdit->lutPath = settings.lutPath;
        }
    }
    m_settings = settings;
    refresh();
}

} // namespace pose
