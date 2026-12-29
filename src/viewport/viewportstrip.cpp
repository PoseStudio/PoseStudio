// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file viewportstrip.cpp
 * @brief Implementation of ViewportStrip. See viewportstrip.h.
 *
 * Both pickers are pose::MenuPickerButton — a push button opening a REAL QMenu — never a
 * QComboBox: that is the one way the dropdown looks and behaves exactly like the File/Edit/Help
 * menus (it inherits the global QMenu QSS in _menumanager.qss); see menupickerbutton.h for why
 * a styled QComboBox popup was tried and abandoned. The shader picker is a pure rendering of
 * scene/shademode.h's table (names, default, group separators); the view picker renders the
 * one view table below, which also drives its caption.
 */

#include "viewportstrip.h"

#include "jointmodebadge.h"
#include "menupickerbutton.h"
#include "scene/shademode.h"

#include <QCoreApplication>
#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QIcon>
#include <QList>
#include <QMenu>
#include <QPoint>
#include <QPushButton>
#include <QSize>
#include <QVBoxLayout>

namespace pose {

namespace {

// The strip's colors, each said once here: the menu bar's surface, the fields' border, and the
// app's selection FILL blue (hover; a checked button). The menus spell the same values in
// _menumanager.qss — a stylesheet file cannot read a C++ constant — so change them together.
constexpr const char* kStripSurface = "#252627";
constexpr const char* kStripBorder = "#555555";
constexpr const char* kStripFill = "#314D7A";

// (The pickers' field style — the closed selector: the menu-bar surface, the hover, the greyed
// state — is MenuPickerButton::fieldStyle, shared with the Render window's toolbar; the QMenu
// each opens is themed globally.)

// The icon buttons' style: the same surface/hover as the picker fields so the strip reads as
// one control. A checkable button (Skeleton) shows its state in the accent and takes a quieter
// hover so the two states stay distinguishable.
QString iconButtonStyle(const QString& objectName, bool checkable) {
    QString style = QStringLiteral("#%1 {"
                                   "  background-color: %2;"
                                   "  border: 1px solid %3;"
                                   "  border-radius: 4px;"
                                   "}")
                        .arg(objectName, QLatin1String(kStripSurface), QLatin1String(kStripBorder));
    if (checkable) {
        style += QStringLiteral("#%1:hover { background-color: #3a3d40; }"
                                "#%1:checked { background-color: %2; }")
                     .arg(objectName, QLatin1String(kStripFill));
    } else {
        style += QStringLiteral("#%1:hover { background-color: %2; }").arg(objectName, QLatin1String(kStripFill));
    }
    return style;
}

// Builds one square icon button squared off to the field height, so the strip aligns whatever
// the font metrics work out to.
QPushButton* makeIconButton(QWidget* parent, const QString& objectName, const QString& iconPath,
                            const QString& toolTip, int fieldHeight, bool checkable) {
    auto* button = new QPushButton(parent);
    button->setObjectName(objectName);
    button->setToolTip(toolTip);
    button->setIcon(QIcon(iconPath));
    button->setIconSize(QSize(16, 16));
    button->setCheckable(checkable);
    button->setStyleSheet(iconButtonStyle(objectName, checkable));
    button->setFixedSize(fieldHeight, fieldHeight);
    return button;
}

// The View picker's FIXED rows: menu order, the preset each row selects, and the group
// separators. The same table supplies the caption for a preset (setView), so the menu label and
// the field label can't disagree. The scene's CAMERAS follow these rows, one entry each by name
// (setCameraNames) — they are the scene's, not this table's.
struct ViewEntry {
    const char* label;
    ViewPreset  preset;
    bool        separatorAfter;
};
constexpr ViewEntry kViewEntries[] = {
    {"Perspective", ViewPreset::Perspective, true}, {"Top View", ViewPreset::Top, false},
    {"Bottom View", ViewPreset::Bottom, true},      {"Front View", ViewPreset::Front, false},
    {"Back View", ViewPreset::Back, true},          {"Left View", ViewPreset::Left, false},
    {"Right View", ViewPreset::Right, false},
};
constexpr int kViewEntryCount = static_cast<int>(sizeof(kViewEntries) / sizeof(kViewEntries[0]));

// Both picker tables (the shade modes in scene/shademode.h and the view entries above) are
// looked up at display time via QCoreApplication::translate("ViewportStrip", ...), so no
// source literal marks their names for the extraction tools. These no-ops keep every name
// present in a generated .ts catalog - without them an lupdate run would report the
// names as vanished and lrelease would drop their translations.
static const char* const kPickerNoops[] = {
    // Shade-mode picker names (scene/shademode.h's kShadeModes, every row):
    QT_TRANSLATE_NOOP("ViewportStrip", "PBR Shaded"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Rendered"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Texture Shaded"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Flat Texture Shaded"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Cartoon Shaded"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Matcap"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Clay Shaded"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Lighting Only"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Silhouette"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Wireframe"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Hidden Line Wireframe"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Clay Shaded Wireframe"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Texture Shaded Wireframe"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Albedo"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Ambient Occlusion"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Roughness Map"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Specular Only"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Normals"),
    QT_TRANSLATE_NOOP("ViewportStrip", "UV Checker"),
    // View-picker names (kViewEntries above, 7 entries):
    QT_TRANSLATE_NOOP("ViewportStrip", "Perspective"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Top View"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Bottom View"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Front View"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Back View"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Left View"),
    QT_TRANSLATE_NOOP("ViewportStrip", "Right View"),
};
// A mode or view added to either table must be added above too; the count guard catches that
// (a rename it cannot: the spelling is checked by nothing).
static_assert(static_cast<int>(sizeof(kPickerNoops) / sizeof(kPickerNoops[0]))
                  == kShadeModeCount + kViewEntryCount,
              "kPickerNoops must list every shade mode and every view name");

} // namespace

ViewportStrip::ViewportStrip(QWidget* owner)
    : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint) {
    // WA_ShowWithoutActivating so revealing the strip doesn't steal focus from the app; its
    // controls still take clicks normally. (See the header for why it is a Qt::Tool top-level.)
    setObjectName(QStringLiteral("ViewportShaderOverlay"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);

    // Two rows: the control strip, and under it (usually empty) the Rendered mode's status line
    // on the left and the joint mouse mode's badge on the right. Hidden widgets take no space, so
    // the strip is one row until one of the two shows.
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(6);
    auto* row = new QHBoxLayout();
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
    column->addLayout(row);

    // QPushButton with text-align:left ignores padding-left, so the field caption gets a small
    // leading indent from a couple of spaces to keep it off the left border (the menu items,
    // which honour padding normally, stay unindented).
    const QString captionPrefix = QStringLiteral("  ");

    // The SHADER picker: a pure rendering of scene/shademode.h — names in table order, the
    // default (PBR) row checked, a separator after each row flagged separatorAfter.
    m_shaderPicker = new MenuPickerButton(this);
    m_shaderPicker->setObjectName(QStringLiteral("ShaderModeButton"));
    m_shaderPicker->setToolTip(tr("Viewport shading mode"));
    m_shaderPicker->setStyleSheet(MenuPickerButton::fieldStyle(QStringLiteral("ShaderModeButton"), 168));
    // The table's names are the single source of truth (Qt-free const char*); they are looked up
    // at run time, and kPickerNoops above is what marks them for the extraction tools.
    QList<MenuPickerButton::Item> shadeItems;
    for (const ShadeMode& mode : kShadeModes) {
        shadeItems.append({QCoreApplication::translate("ViewportStrip", mode.name),
                           mode.separatorAfter, QString()});
    }
    m_shaderPicker->setItems(shadeItems);
    m_shaderPicker->setCaptionPrefix(captionPrefix);
    m_shaderPicker->setCurrentIndex(kDefaultShadeMode);
    connect(m_shaderPicker, &MenuPickerButton::currentChanged, this, &ViewportStrip::shadeModeSelected);
    row->addWidget(m_shaderPicker);

    // The VIEW picker: the Perspective view, the six flat views (the same ones the 1/3/7 keys
    // reach), grouped by axis, and under them every camera of the scene by name. Its caption
    // READS the current view via setView, so the keys, the View menu, and this picker all agree
    // on where the viewport is looking from.
    m_viewPicker = new MenuPickerButton(this);
    m_viewPicker->setObjectName(QStringLiteral("ViewPresetButton"));
    m_viewPicker->setToolTip(tr("Camera view"));
    m_viewPicker->setStyleSheet(MenuPickerButton::fieldStyle(QStringLiteral("ViewPresetButton"), 132));
    m_viewPicker->setProperty("testId", QStringLiteral("viewport.view")); // (the scripted test's `ui pick`)
    m_viewPicker->setCaptionPrefix(captionPrefix);
    rebuildViewItems();
    // The global QMenu::item padding is tight on the right (built for the long menu-bar
    // entries); these short labels need breathing room so the dropdown doesn't read as a
    // sliver, and the menu is at least as wide as its field, like a combo's popup.
    m_viewPicker->pickerMenu()->setStyleSheet(QStringLiteral("QMenu::item { padding: 6px 28px 6px 6px; }"));
    m_viewPicker->pickerMenu()->setMinimumWidth(m_viewPicker->sizeHint().width());
    connect(m_viewPicker, &MenuPickerButton::currentChanged, this, [this](int index) {
        if (index >= 0 && index < kViewEntryCount) {
            emit viewSelected(kViewEntries[index].preset, -1);
        } else if (index >= kViewEntryCount && index < kViewEntryCount + m_cameraNames.size()) {
            emit viewSelected(ViewPreset::Camera, index - kViewEntryCount);
        }
    });
    // VR Mode, at the bottom of the view picker — off the camera views by a separator, since it
    // is not a view: the headset shows the scene and this viewport mirrors it. An action of its
    // own, outside the picker's exclusive view group, so the caption keeps reading the camera.
    // It only ASKS (vrModeToggled): the check mark is put back and the real state arrives
    // through setVrActive once the headset has the scene — a start that cannot happen (no
    // headset) leaves it as it was.
    // (A TRAILING action of the picker: kept under the views by every rebuild of the list — the
    // cameras come and go.)
    m_vrMenuAction = new QAction(tr("VR Mode"), this);
    m_vrMenuAction->setCheckable(true);
    connect(m_vrMenuAction, &QAction::triggered, this, [this](bool on) {
        m_vrMenuAction->setChecked(!on);
        emit vrModeToggled(on);
    });
    m_viewPicker->setTrailingActions({m_vrMenuAction});
    row->addWidget(m_viewPicker);

    // "Home": the view it is pressed in back to that view's default. "Ground": drop the figure
    // onto the floor plane — its CURRENT pose's lowest point lands on y = 0 (a knee bend lifts
    // the feet off the floor; this puts them back). "Skeleton": toggle the skeleton overlay
    // (the joint→parent bone lines drawn over the figure) — a persistent on/off view control
    // (unlike the one-shot Home/Ground), so it's checkable and shows its state; off by default,
    // joints are grabbed directly on the figure and stay clickable either way.
    const int fieldHeight = m_shaderPicker->sizeHint().height();

    // The Render button, FIRST in the row (left of the shader picker): Render -> Render Image,
    // F12 — the Render window opens and the render starts. Inserted at the row's front here,
    // once the pickers' height (which squares every icon button) is known.
    m_renderButton = makeIconButton(this, QStringLiteral("ViewportRenderButton"),
                                    QStringLiteral(":/resources/icons/render.png"),
                                    tr("Render the scene (F12)"), fieldHeight, false);
    m_renderButton->setProperty("testId", QStringLiteral("viewport.render")); // (the scripted test's `ui click`)
    connect(m_renderButton, &QPushButton::clicked, this, &ViewportStrip::renderClicked);
    row->insertWidget(0, m_renderButton);

    // The VR button, right of the view picker: enters / leaves VR Mode and is LIT while it is
    // on (the checkable icon-button look the Skeleton button has). Like the picker's entry it
    // only asks; the lit state is the viewport's (setVrActive).
    m_vrButton = makeIconButton(this, QStringLiteral("ViewportVrButton"),
                                QStringLiteral(":/resources/icons/vr-mode.png"),
                                tr("Enter or leave VR Mode"), fieldHeight, true);
    connect(m_vrButton, &QPushButton::clicked, this, [this](bool on) {
        m_vrButton->setChecked(!on); // back until the state is real
        emit vrModeToggled(on);
    });
    row->addWidget(m_vrButton);

    m_homeButton = makeIconButton(this, QStringLiteral("ViewportHomeButton"),
                                  QStringLiteral(":/resources/icons/home.png"),
                                  tr("Reset this view to its default position"), fieldHeight, false);
    m_homeButton->setProperty("testId", QStringLiteral("viewport.home")); // (the scripted test's `ui click`)
    connect(m_homeButton, &QPushButton::clicked, this, &ViewportStrip::homeClicked);
    row->addWidget(m_homeButton);

    m_groundButton = makeIconButton(this, QStringLiteral("ViewportGroundButton"),
                                    QStringLiteral(":/resources/icons/ground.png"),
                                    tr("Move the selected figure or object to the ground"), fieldHeight, false);
    connect(m_groundButton, &QPushButton::clicked, this, &ViewportStrip::groundClicked);
    row->addWidget(m_groundButton);

    m_skeletonButton = makeIconButton(this, QStringLiteral("ViewportSkeletonButton"),
                                      QStringLiteral(":/resources/icons/skeleton.png"),
                                      tr("Toggle the skeleton overlay"), fieldHeight, true);
    // Only USER toggles reach the owner: setSkeletonChecked mirrors external state with the
    // button's signals blocked, so the View menu → owner → strip round-trip stays one hop.
    connect(m_skeletonButton, &QPushButton::toggled, this, &ViewportStrip::skeletonToggled);
    row->addWidget(m_skeletonButton);

    // The Selection button: straight to Preferences → Selection, where the selection outline and
    // the joint highlight are switched on and off and given their color and opacity.
    m_selectionButton = makeIconButton(this, QStringLiteral("ViewportSelectionButton"),
                                       QStringLiteral(":/resources/icons/selection.png"),
                                       tr("Selection outline and joint highlight settings"), fieldHeight, false);
    m_selectionButton->setProperty("testId", QStringLiteral("viewport.selection")); // (the scripted test's `ui click`)
    connect(m_selectionButton, &QPushButton::clicked, this, &ViewportStrip::selectionSettingsClicked);
    row->addWidget(m_selectionButton);

    // The joint-mode badge, under the strip's right end (below the Skeleton button): visible
    // only while the joint mouse mode is on (B / S / T with a joint selected: setJointModeBadge).
    m_modeBadge = new JointModeBadge(this, fieldHeight);
    m_modeBadge->hide();
    // The status line, under the strip's left end (below the Render button and the shading
    // picker that turns the modes on): what the Rendered mode is doing, or how far the Cartoon
    // Shaded mode's cartoon maps have come — visible only while either has something to say
    // (showStatusLine).
    m_renderStatus = new QLabel(this);
    m_renderStatus->setObjectName(QStringLiteral("ViewportRenderStatus"));
    m_renderStatus->setStyleSheet(QStringLiteral("QLabel#ViewportRenderStatus { background-color: %1; color: #c7c8cb; "
                                                 "border: 1px solid #3a3b3d; border-radius: 4px; padding: 3px 8px; "
                                                 "font-size: 12px; }")
                                      .arg(QLatin1String(kStripSurface)));
    m_renderStatus->setProperty("testId", QStringLiteral("viewport.renderstatus"));
    m_renderStatus->hide();
    auto* badgeRow = new QHBoxLayout();
    badgeRow->setContentsMargins(0, 0, 0, 0);
    badgeRow->addWidget(m_renderStatus);
    badgeRow->addStretch(1);
    badgeRow->addWidget(m_modeBadge);
    column->addLayout(badgeRow);

    adjustSize();
}

void ViewportStrip::anchorTo(const QWidget* container) {
    m_anchor = container;
    if (!container || !container->isVisible()) {
        return;
    }
    // (The layout brought up to date FIRST: a widget of the second row that has just been hidden
    // has only POSTED its layout request, and that row's own layout still remembers the height
    // it had — sized by that, the strip kept an empty band under its buttons once the status
    // line or the badge had shown and gone: invisible, the strip being see-through, but a piece
    // of the strip's window lying over the viewport all the same.)
    if (QLayout* own = layout()) {
        own->activate();
    }
    adjustSize();
    constexpr int margin = 12;
    const QPoint  topRight = container->mapToGlobal(QPoint(container->width(), 0));
    move(topRight.x() - width() - margin, topRight.y() + margin);
}

void ViewportStrip::rebuildViewItems() {
    QList<MenuPickerButton::Item> viewItems;
    // Same single-source rule as the shader picker: the table owns the fixed labels,
    // kPickerNoops marks them for extraction. The cameras' names are the user's own.
    for (int i = 0; i < kViewEntryCount; ++i) {
        const ViewEntry& entry = kViewEntries[i];
        // (The last fixed row closes its group only when cameras follow it.)
        const bool separator = entry.separatorAfter || (i == kViewEntryCount - 1 && !m_cameraNames.isEmpty());
        viewItems.append({QCoreApplication::translate("ViewportStrip", entry.label), separator, QString()});
    }
    for (const QString& name : std::as_const(m_cameraNames)) {
        viewItems.append({name, false, tr("Look through this camera")});
    }
    m_viewPicker->setItems(viewItems);
    setView(m_view, m_viewCamera);
}

void ViewportStrip::setCameraNames(const QStringList& names) {
    if (names == m_cameraNames) {
        return; // (told at every camera edit: the menu is rebuilt only when the names changed)
    }
    m_cameraNames = names;
    rebuildViewItems();
    adjustSize(); // (a long camera name widens the field)
}

void ViewportStrip::setView(ViewPreset view, int camera) {
    m_view = view;
    m_viewCamera = camera;
    if (view == ViewPreset::Camera) {
        if (camera >= 0 && camera < m_cameraNames.size()) {
            m_viewPicker->setCurrentIndex(kViewEntryCount + camera);
        } else {
            m_viewPicker->setDetachedCaption(tr("Camera")); // (its name has not arrived yet)
        }
        return;
    }
    for (int i = 0; i < kViewEntryCount; ++i) {
        if (kViewEntries[i].preset == view) {
            m_viewPicker->setCurrentIndex(i);
            return;
        }
    }
}

void ViewportStrip::setShadeMode(int mode) {
    m_shaderPicker->setCurrentIndex(mode); // mirrors the window; setCurrentIndex emits nothing
}

void ViewportStrip::setSkeletonChecked(bool on) {
    if (m_skeletonButton->isChecked() == on) {
        return;
    }
    m_skeletonButton->blockSignals(true);
    m_skeletonButton->setChecked(on);
    m_skeletonButton->blockSignals(false);
}

void ViewportStrip::setJointModeBadge(int kind) {
    const bool was = m_modeBadge->isVisibleTo(this);
    m_modeBadge->setMode(kind);
    m_modeBadge->setVisible(kind >= 0);
    if (was != (kind >= 0)) {
        anchorTo(m_anchor); // the strip grew or shrank by a row
    }
}

void ViewportStrip::setRenderStatus(const QString& text) {
    if (m_renderStatusText != text) {
        m_renderStatusText = text;
        showStatusLine();
    }
}

void ViewportStrip::setCartoonStatus(const QString& text) {
    if (m_cartoonStatusText != text) {
        m_cartoonStatusText = text;
        showStatusLine();
    }
}

void ViewportStrip::setHairStatus(const QString& text) {
    if (m_hairStatusText != text) {
        m_hairStatusText = text;
        showStatusLine();
    }
}

void ViewportStrip::showStatusLine() {
    // (The Rendered mode's word first: see setRenderStatus for why the two cannot simply share
    // one slot. The hair's where neither mode has one.)
    const QString& text = !m_renderStatusText.isEmpty() ? m_renderStatusText
                          : !m_cartoonStatusText.isEmpty() ? m_cartoonStatusText : m_hairStatusText;
    const bool     was = m_renderStatus->isVisibleTo(this);
    m_renderStatus->setText(text);
    m_renderStatus->setVisible(!text.isEmpty());
    if (was != !text.isEmpty()) {
        anchorTo(m_anchor); // the strip grew or shrank by a row
    } else if (!text.isEmpty()) {
        adjustSize(); // (the text's width changed)
    }
}

void ViewportStrip::setVrActive(bool on) {
    // (setChecked raises toggled, not clicked / triggered: the user-only signals stay quiet.)
    m_vrButton->setChecked(on);
    m_vrMenuAction->setChecked(on);
}

} // namespace pose
