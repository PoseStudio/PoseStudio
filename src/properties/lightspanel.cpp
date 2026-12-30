// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file lightspanel.cpp
 * @brief Implements the "Lights" properties tab (see lightspanel.h).
 */

#include "lightspanel.h"

#include "colorswatch.h"
#include "dragnumberbox.h"
#include "menupickerbutton.h"
#include "propertyrows.h"
#include "viewportwidget.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <glm/glm.hpp>

#include <algorithm>
#include <vector>

namespace pose {

using colorswatch::displayColor;
using colorswatch::linearColor;

namespace {

/// The kinds' names are scenelight.h's Qt-free literals (lightKindName — also what a new light is
/// named after); these are the same literals where a translation extractor finds them (the
/// viewport strip's rule for its picker tables). A kind added to LightKind is added here: the
/// count is asserted.
const char* const kKindNoops[] = {
    QT_TRANSLATE_NOOP("LightsPanel", "Point Light"),
    QT_TRANSLATE_NOOP("LightsPanel", "Spot Light"),
    QT_TRANSLATE_NOOP("LightsPanel", "Area Light"),
    QT_TRANSLATE_NOOP("LightsPanel", "Sun"),
};
static_assert(sizeof(kKindNoops) / sizeof(kKindNoops[0]) == kLightKindCount,
              "a LightKind is missing from kKindNoops (or the other way round)");

/// A kind's name as the tab shows it: in the Add Light menu and the Kind picker.
QString kindLabel(LightKind kind) {
    return QCoreApplication::translate("LightsPanel", lightKindName(kind));
}

} // namespace

LightsPanel::LightsPanel(ViewportWidget* viewport, QWidget* parent) : QWidget(parent), m_viewport(viewport) {
    setObjectName(QStringLiteral("LightsPanel"));
    buildUi();
    if (m_viewport) {
        connect(m_viewport, &ViewportWidget::lightsChanged, this, &LightsPanel::refresh);
    }
    refresh();
}

double LightsPanel::fieldValue(const SceneLight& light, Field which) {
    switch (which) {
    case Temperature: return light.temperatureK;
    case Intensity: return light.intensity;
    case Radius: return light.radius * 100.0;
    case Cone: return light.coneDeg;
    case Blend: return light.blend * 100.0;
    case Width: return light.width * 100.0;
    case Height: return light.height * 100.0;
    case SunAngle: return light.sunAngleDeg;
    case PosX: return light.position.x * 100.0;
    case PosY: return light.position.y * 100.0;
    case PosZ: return light.position.z * 100.0;
    case Turn: return light.turnDeg;
    case Tilt: return light.tiltDeg;
    default: return 0.0;
    }
}

void LightsPanel::setFieldValue(SceneLight& light, Field which, double value) {
    const float v = static_cast<float>(value);
    switch (which) {
    case Temperature: light.temperatureK = v; break;
    case Intensity: light.intensity = v; break;
    case Radius: light.radius = v / 100.0f; break;
    case Cone: light.coneDeg = v; break;
    case Blend: light.blend = v / 100.0f; break;
    case Width: light.width = v / 100.0f; break;
    case Height: light.height = v / 100.0f; break;
    case SunAngle: light.sunAngleDeg = v; break;
    case PosX: light.position.x = v / 100.0f; break;
    case PosY: light.position.y = v / 100.0f; break;
    case PosZ: light.position.z = v / 100.0f; break;
    case Turn: light.turnDeg = v; break;
    case Tilt: light.tiltDeg = v; break;
    default: break;
    }
}

double LightsPanel::defaultFieldValue(LightKind kind, Field which) {
    SceneLight fresh; // (the struct's defaults ARE the tab's: nothing is typed a second time here)
    fresh.kind = kind;
    fresh.intensity = defaultLightIntensity(kind);
    return fieldValue(fresh, which);
}

bool LightsPanel::fieldApplies(LightKind kind, Field which) {
    switch (which) {
    case Radius: return kind == LightKind::Point || kind == LightKind::Spot;
    case Cone:
    case Blend: return kind == LightKind::Spot;
    case Width:
    case Height: return kind == LightKind::Area;
    case SunAngle: return kind == LightKind::Sun;
    case Turn:
    case Tilt: return kind != LightKind::Point; // (a point light shines every way: its aim is only its marker's)
    default: return true;
    }
}

void LightsPanel::addRow(QFormLayout* form, Field which, const QString& label, const QString& tip, double lo, double hi,
                         double step, int decimals) {
    Row& row = m_rows[static_cast<std::size_t>(which)];
    row = propertyrows::makeScrubRow(label, tip, lo, hi, step, decimals);
    row.form = form;
    m_labelColumn.add(row.label);
    if (which == PosX || which == PosY || which == PosZ) {
        row.box->setOrigin(0.0);
        row.box->setScrubSpan(400.0); // a sweep of the box is four metres: a light is placed, not flung
    } else if (which == Turn || which == Tilt) {
        row.box->setOrigin(0.0);
    } else if (which == Temperature) {
        // (The fill from the neutral 5500 K: a warm light fills to the left, a cool one to the right;
        // a sweep of the box is 6000 K.)
        row.box->setOrigin(kNeutralTemperatureK);
        row.box->setScrubSpan(6000.0);
    } else if (which == Width || which == Height) {
        // (The step grid on round numbers: from the rows' minimum of 1 cm a scrub in steps of 5
        // walked 76, 81, 86 from the default 80. Anchored at 0: 75, 80, 85. The fill is unchanged.)
        row.box->setOrigin(0.0);
    }
    row.box->setProperty("testId", QStringLiteral("lights.field")); // (the scripted test's `ui`: the Field's number)
    // One undo entry per completed gesture (a scrub or a type-in), not one per value it passes
    // through: the box brackets the user's changes with these two signals.
    connect(row.box, &DragNumberBox::editingStarted, this, [this]() {
        if (m_viewport) {
            m_viewport->beginLightEdit();
        }
    });
    connect(row.box, &DragNumberBox::editingFinished, this, [this]() {
        if (m_viewport) {
            m_viewport->endLightEdit();
        }
    });
    connect(row.box, &DragNumberBox::valueChanged, this,
            [this, which](double value) { setSelected([which, value](SceneLight& light) { setFieldValue(light, which, value); }); });
    // Back to what a new light of the light's kind has (its tooltip: refresh, which knows the kind).
    connect(row.restore, &QToolButton::clicked, this, [this, which]() {
        editSelected([which](SceneLight& light) { setFieldValue(light, which, defaultFieldValue(light.kind, which)); });
    });
    form->addRow(row.label, row.field);
}

void LightsPanel::buildUi() {
    const propertyrows::ScrollColumn tab = propertyrows::makeScrollColumn(this, QStringLiteral("LightsContent"), 12);
    QVBoxLayout*                     col = tab.column;

    buildList(col);

    // --- The selected light: everything below the list, greyed with no light selected ---
    m_details = new QWidget;
    auto* details = new QVBoxLayout(m_details);
    details->setContentsMargins(0, 0, 0, 0);
    details->setSpacing(12);
    // (The rows are BUILT in the Field enum's order — the Light group's, then the Placement
    // group's: the scripted `ui set lights.field <n>` counts them as built.)
    buildLightGroup(details);
    buildPlacementGroup(details);

    col->addWidget(m_details);
    col->addStretch(1);
    tab.finish();
}

void LightsPanel::buildList(QVBoxLayout* col) {
    // --- The list: which light, add, delete ---
    QFormLayout* list = propertyrows::addGroup(col, tr("Lights"));
    m_picker = new MenuPickerButton;
    propertyrows::stylePickerField(m_picker);
    m_picker->setToolTip(tr("The light shown below. Clicking a light's marker in the viewport selects it."));
    m_picker->setProperty("testId", QStringLiteral("lights.picker"));
    connect(m_picker, &MenuPickerButton::currentChanged, this, [this](int index) {
        if (m_viewport) {
            m_viewport->selectLight(index);
        }
    });
    list->addRow(m_picker);

    auto* buttons = new QWidget;
    auto* buttonRow = new QHBoxLayout(buttons);
    buttonRow->setContentsMargins(0, 0, 0, 0);
    buttonRow->setSpacing(8);
    m_add = new QPushButton(tr("Add Light"));
    m_add->setObjectName(QStringLiteral("PropertyResetButton"));
    m_add->setToolTip(tr("Adds a light two metres from the figure, above it and aimed at it. Each new light stands a step "
                         "further round than the last."));
    auto* addMenu = new QMenu(m_add);
    for (const LightKind kind : {LightKind::Point, LightKind::Spot, LightKind::Area, LightKind::Sun}) {
        QAction* action = addMenu->addAction(kindLabel(kind));
        connect(action, &QAction::triggered, this, [this, kind]() {
            if (m_viewport) {
                m_viewport->addLight(kind);
            }
        });
    }
    m_add->setMenu(addMenu);
    m_remove = new QPushButton(tr("Delete Light"));
    m_remove->setObjectName(QStringLiteral("PropertyResetButton"));
    m_remove->setToolTip(tr("Removes the light shown below (the Delete key does the same while it is selected in the viewport)"));
    m_remove->setProperty("testId", QStringLiteral("lights.remove"));
    connect(m_remove, &QPushButton::clicked, this, [this]() {
        if (m_viewport && m_viewport->selectedLight() >= 0) {
            m_viewport->removeLight(m_viewport->selectedLight());
        }
    });
    buttonRow->addWidget(m_add);
    buttonRow->addWidget(m_remove);
    buttonRow->addStretch(1);
    list->addRow(buttons);

    m_empty = new QLabel(tr("The scene has no light objects yet: it is lit by its environment and the key light "
                            "(the Environment tab). Add Light places a lamp, a spotlight, a softbox or a sun of "
                            "your own."));
    propertyrows::styleHint(m_empty);
    m_empty->setWordWrap(true);
    list->addRow(m_empty);
}

void LightsPanel::buildLightGroup(QVBoxLayout* details) {
    QFormLayout* light = propertyrows::addGroup(details, tr("Light"));
    m_name = new QLineEdit;
    m_name->setObjectName(QStringLiteral("LightNameEdit"));
    m_name->setToolTip(tr("The light's name"));
    // (`inlineEdit`: an Esc typed here is the field's — the application's Esc-deselects filter
    // leaves it alone, and the event filter below makes it drop what was typed.)
    m_name->setProperty("inlineEdit", true);
    m_name->setProperty("testId", QStringLiteral("lights.name"));
    m_name->installEventFilter(this);
    connect(m_name, &QLineEdit::editingFinished, this, [this]() {
        // The text is the name of the light it was typed FOR. With another light selected under
        // the field since (a script, a VR controller, a platform that hands the viewport its
        // click before the field hears of the focus loss), it is nobody's: dropped, never made
        // the newly selected light's name.
        if (!m_viewport || m_viewport->selectedLight() != m_nameLight) {
            refresh();
            return;
        }
        const QString text = m_name->text().trimmed();
        if (!text.isEmpty()) {
            editSelected([text](SceneLight& l) { l.name = text.toStdString(); });
        } else {
            refresh();
        }
    });
    light->addRow(tr("Name"), m_name);
    m_labelColumn.add(qobject_cast<QLabel*>(light->labelForField(m_name)));

    m_kind = new MenuPickerButton;
    propertyrows::stylePickerField(m_kind);
    m_kind->setToolTip(tr("What the light is: a Point light shines every way from a point; a Spot light is a point light "
                          "held to a cone; an Area light is a rectangle that shines from one face, a softbox; a Sun "
                          "shines the same way and as brightly everywhere."));
    m_kind->setProperty("testId", QStringLiteral("lights.kind"));
    QList<MenuPickerButton::Item> kinds;
    for (const LightKind kind : {LightKind::Point, LightKind::Spot, LightKind::Area, LightKind::Sun}) {
        kinds.push_back({kindLabel(kind), false, QString()});
    }
    m_kind->setItems(kinds);
    // The kind alone changes: the light keeps its Intensity NUMBER, whose meaning is the kind's (a
    // Sun's is its brightness everywhere, the others' their brightness a metre away) — a lamp two
    // metres from the figure turned into a Sun lights her four times as brightly until the number
    // is brought down.
    connect(m_kind, &MenuPickerButton::currentChanged, this, [this](int index) {
        editSelected([index](SceneLight& l) { l.kind = static_cast<LightKind>(std::clamp(index, 0, kLightKindCount - 1)); });
    });
    light->addRow(tr("Kind"), m_kind);
    m_labelColumn.add(qobject_cast<QLabel*>(light->labelForField(m_kind)));

    m_enabled = new QCheckBox(tr("Switched on"));
    m_enabled->setToolTip(tr("Off, the light stays where it is and lights nothing"));
    m_enabled->setProperty("testId", QStringLiteral("lights.enabled"));
    connect(m_enabled, &QCheckBox::toggled, this, [this](bool on) { editSelected([on](SceneLight& l) { l.enabled = on; }); });
    light->addRow(m_enabled);

    addRow(light, Temperature, tr("Temperature (K)"),
           tr("The color temperature of the light, in kelvin: 5500 is white daylight, lower is warmer (a tungsten lamp "
              "3200, a candle 1900), higher cooler (a cloudy sky 6500, shade 7500). The Gel below colors it further."),
           kTemperatureMinK, kTemperatureMaxK, 100.0, 0);
    m_color = colorswatch::makeSwatch();
    m_color->setToolTip(tr("The light's gel: the color of a filter over it. White lets the Temperature's color "
                           "through as it is."));
    m_color->setProperty("testId", QStringLiteral("lights.color"));
    connect(m_color, &QPushButton::clicked, this, &LightsPanel::pickColor);
    auto* colorRestore = propertyrows::makeRestoreButton();
    colorRestore->setToolTip(tr("Back to white: no gel"));
    connect(colorRestore, &QToolButton::clicked, this, [this]() { editSelected([](SceneLight& l) { l.color = SceneLight().color; }); });
    QWidget* colorField = propertyrows::rowWithRestore(m_color, colorRestore);
    light->addRow(tr("Gel"), colorField);
    m_labelColumn.add(qobject_cast<QLabel*>(light->labelForField(colorField)));

    addRow(light, Intensity, tr("Intensity"),
           tr("How brightly the light lights a surface facing it, one metre away — in the units of the Environment "
              "tab's Key Intensity. Twice as far away it lights a quarter as much. A Sun is this bright everywhere."),
           0.0, 100.0, 0.5, 1);
    addRow(light, Radius, tr("Radius (cm)"),
           tr("The size of the source. A larger source casts softer shadows in a render; it is no brighter."), 0.0, 200.0,
           1.0, 0);
    addRow(light, Cone, tr("Cone (°)"), tr("How wide the spotlight's cone is, edge to edge"), 1.0, 179.0, 1.0, 0);
    addRow(light, Blend, tr("Edge (%)"),
           tr("How much of the cone its edge fades over: 0 is a hard-edged circle of light, 100 fades from the middle out"),
           0.0, 100.0, 1.0, 0);
    addRow(light, Width, tr("Width (cm)"),
           tr("The area light's width. A larger light casts softer shadows in a render; the subject is no brighter."), 1.0,
           1000.0, 5.0, 0);
    addRow(light, Height, tr("Height (cm)"), tr("The area light's height"), 1.0, 1000.0, 5.0, 0);
    addRow(light, SunAngle, tr("Size (°)"),
           tr("How large the sun is in the sky: a larger one casts softer shadows in a render"), 0.0, 45.0, 0.5, 1);

    m_shadow = new QCheckBox(tr("Casts shadows in a render"));
    m_shadow->setToolTip(tr("Whether the light casts shadows when the scene is rendered, and in the Rendered viewport mode. "
                            "The PBR Shaded mode draws shadows for the key light alone."));
    m_shadow->setProperty("testId", QStringLiteral("lights.shadow"));
    connect(m_shadow, &QCheckBox::toggled, this, [this](bool on) { editSelected([on](SceneLight& l) { l.castShadow = on; }); });
    light->addRow(m_shadow);
}

void LightsPanel::buildPlacementGroup(QVBoxLayout* details) {
    QFormLayout* place = propertyrows::addGroup(details, tr("Placement"));
    addRow(place, PosX, tr("Left-Right (cm)"), tr("Where the light stands: to the figure's left (positive) or right"),
           -5000.0, 5000.0, 1.0, 0);
    addRow(place, PosY, tr("Up-Down (cm)"), tr("How high the light stands over the floor"), 0.0, 5000.0, 1.0, 0);
    addRow(place, PosZ, tr("Back-Forward (cm)"),
           tr("Where the light stands: in front of the figure (positive, the way an unturned figure faces) or behind"),
           -5000.0, 5000.0, 1.0, 0);
    addRow(place, Turn, tr("Turn (°)"),
           tr("Where the light shines, about the vertical: 0 shines toward the back of the scene — at a figure from her "
              "front — and positive values swing the beam toward her right, counter-clockwise seen from above."),
           -180.0, 180.0, 1.0, 0);
    addRow(place, Tilt, tr("Tilt (°)"), tr("Where the light shines, below the horizon: 0 is level, 90 straight down, negative up"),
           -90.0, 90.0, 1.0, 0);
    m_aim = new QPushButton(tr("Aim at Subject"));
    m_aim->setObjectName(QStringLiteral("PropertyResetButton"));
    m_aim->setToolTip(tr("Turns the light to shine at the figure from where it stands (after moving it, say)"));
    m_aim->setProperty("testId", QStringLiteral("lights.aim"));
    connect(m_aim, &QPushButton::clicked, this, [this]() {
        if (m_viewport && m_viewport->selectedLight() >= 0) {
            m_viewport->aimLightAtSubject(m_viewport->selectedLight());
        }
    });
    place->addRow(m_aim);

    auto* hint = new QLabel(tr("In the viewport, drag a light's marker to move it (the mouse wheel moves it nearer or "
                               "farther), right-click it for its menu. The PBR Shaded mode lights the scene with up to "
                               "eight lights and draws shadows for the key light alone; the Rendered mode and a render "
                               "trace every light, shadows and bounced light included."));
    propertyrows::styleHint(hint);
    hint->setWordWrap(true);
    details->addWidget(hint);
}

void LightsPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // The Light and the Placement groups are two forms: one label column for both
    // (propertyrows::alignLabelColumn, which also says why this waits for the first show).
    m_labelColumn.alignOnce();
}

void LightsPanel::refresh() {
    const std::vector<SceneLight> lights = m_viewport ? m_viewport->lights() : std::vector<SceneLight>();
    const int selected = m_viewport ? m_viewport->selectedLight() : -1;
    const bool has = selected >= 0 && static_cast<std::size_t>(selected) < lights.size();

    // The picker: every light by name, the selected one current. Its menu is rebuilt only when
    // the names changed: this runs at every frame of a marker's drag, and a rebuild makes every
    // action anew (and closes an open menu).
    {
        const QSignalBlocker blocker(m_picker);
        QStringList names;
        for (const SceneLight& light : lights) {
            names.push_back(QString::fromStdString(light.name));
        }
        if (names != m_pickerNames) {
            m_pickerNames = names;
            QList<MenuPickerButton::Item> items;
            for (const QString& name : names) {
                items.push_back({name, false, QString()});
            }
            m_picker->setItems(items);
        }
        if (has) {
            m_picker->setCurrentIndex(selected);
        } else {
            m_picker->setDetachedCaption(lights.empty() ? tr("No lights") : tr("Select a light"));
        }
        m_picker->setEnabled(!lights.empty());
    }
    m_remove->setEnabled(has);
    m_empty->setVisible(lights.empty());
    m_details->setEnabled(has);
    m_details->setVisible(!lights.empty());

    const SceneLight light = has ? lights[static_cast<std::size_t>(selected)] : SceneLight();
    {
        const QSignalBlocker b1(m_name), b2(m_kind), b3(m_enabled), b4(m_shadow);
        // (A field being typed in is left alone — unless what it shows is ANOTHER light's now:
        // text typed for the light shown before must not outlive it.)
        if (!m_name->hasFocus() || selected != m_nameLight) {
            m_name->setText(has ? QString::fromStdString(light.name) : QString());
        }
        m_nameLight = has ? selected : -1;
        m_kind->setCurrentIndex(static_cast<int>(light.kind));
        m_enabled->setChecked(light.enabled);
        m_shadow->setChecked(light.castShadow);
    }
    colorswatch::setSwatchColor(m_color, displayColor(light.color), has);
    // (The restore buttons name their value, which is the kind's: a Sun's Intensity goes back to 1.)
    const bool restoreKindChanged = m_restoreTipKind != static_cast<int>(light.kind);
    m_restoreTipKind = static_cast<int>(light.kind);
    for (int f = 0; f < FieldCount; ++f) {
        Row& row = m_rows[static_cast<std::size_t>(f)];
        if (row.box == nullptr) {
            continue;
        }
        const bool applies = fieldApplies(light.kind, static_cast<Field>(f));
        row.form->setRowVisible(row.field, applies);
        if (restoreKindChanged) {
            row.restore->setToolTip(tr("Back to %1").arg(defaultFieldValue(light.kind, static_cast<Field>(f))));
        }
        const QSignalBlocker blocker(row.box);
        row.box->setValue(fieldValue(light, static_cast<Field>(f)));
    }
    m_aim->setVisible(fieldApplies(light.kind, Turn)); // (nothing to aim on a point light)

    if (m_colorPick.isOpen() && m_colorLight != selected) {
        m_colorPick.abandon(); // the color being picked was another light's: it stays as picked
    }
}

bool LightsPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_name && event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        // ESC DROPS WHAT WAS TYPED. A line edit has no cancel of its own: it ignored the key, kept
        // the text, and committed it as the name the next time the field lost the focus.
        const std::vector<SceneLight> lights = m_viewport ? m_viewport->lights() : std::vector<SceneLight>();
        const int                     selected = m_viewport ? m_viewport->selectedLight() : -1;
        const bool                    has = selected >= 0 && static_cast<std::size_t>(selected) < lights.size();
        m_name->setText(has ? QString::fromStdString(lights[static_cast<std::size_t>(selected)].name) : QString());
        m_name->clearFocus();
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

void LightsPanel::setSelected(const std::function<void(SceneLight&)>& change) {
    if (!m_viewport) {
        return;
    }
    const std::vector<SceneLight> lights = m_viewport->lights();
    const int                     selected = m_viewport->selectedLight();
    if (selected < 0 || static_cast<std::size_t>(selected) >= lights.size()) {
        return;
    }
    SceneLight light = lights[static_cast<std::size_t>(selected)];
    change(light);
    m_viewport->setLight(selected, light);
}

void LightsPanel::editSelected(const std::function<void(SceneLight&)>& change) {
    if (!m_viewport || !m_viewport->beginLightEdit()) {
        return;
    }
    setSelected(change);
    m_viewport->endLightEdit();
    refresh();
}

void LightsPanel::pickColor() {
    if (!m_viewport || m_viewport->selectedLight() < 0) {
        return;
    }
    if (m_colorPick.isOpen()) {
        m_colorPick.raise();
        return;
    }
    if (!m_viewport->beginLightEdit()) {
        return;
    }
    const std::vector<SceneLight> lights = m_viewport->lights();
    m_colorLight = m_viewport->selectedLight();
    // (Cancel puts back the light's own linear color, exactly — not the display color the dialog
    // opened on taken back to linear, which differs in the last digits and would register an
    // undo entry for a pick that changed nothing.)
    const glm::vec3 linearAtOpen = lights[static_cast<std::size_t>(m_colorLight)].color;
    const QColor    atOpen = displayColor(linearAtOpen);
    // The color is judged on the scene, behind the dialog, while it changes (colorswatch.h).
    const auto apply = [this](const QColor& c) {
        if (!m_viewport || !c.isValid() || m_viewport->selectedLight() != m_colorLight) {
            return;
        }
        setSelected([c](SceneLight& l) { l.color = linearColor(c); });
    };
    m_colorPick.open(this, tr("Light Color"), atOpen, apply, [this, linearAtOpen](colorswatch::ColorPick::Outcome outcome) {
        if (outcome == colorswatch::ColorPick::Outcome::Cancelled && m_viewport && m_viewport->selectedLight() == m_colorLight) {
            setSelected([linearAtOpen](SceneLight& l) { l.color = linearAtOpen; }); // Cancel: the color as it was when the dialog opened
        }
        if (m_viewport) {
            m_viewport->endLightEdit(); // one undo entry for the whole pick
        }
        m_colorLight = -1;
        refresh();
    });
}

} // namespace pose
