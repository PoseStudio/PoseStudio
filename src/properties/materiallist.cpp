// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file materiallist.cpp
 * @brief The Materials tab's material list. See materiallist.h.
 */

#include "materiallist.h"

#include "colorcurves.h"
#include "constants.h"
#include "envlever.h"
#include "preferencesmanager.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace pose {

namespace {

constexpr int kRowHeight = 24;   // a row, in logical pixels
constexpr int kBallPx = 18;      // the material's ball
constexpr int kEyePx = 16;       // the eye's square
/// POSESTUDIO_MATERIAL_LIST_SHIFT_TOGGLES=1: a Shift + click toggles a row as a Ctrl + click does
/// (the list as first built, 2026-12-23), where it selects the run from the anchor.
const bool kShiftToggles = envSet("POSESTUDIO_MATERIAL_LIST_SHIFT_TOGGLES");

constexpr int kLeastRows = 3;    // the grip's range …
constexpr int kMostRows = 40;    // … in rows
constexpr int kDefaultRows = 6;  // the rows shown at first
constexpr int kZoneRole = Qt::UserRole + 1; // a row's material index

/// A LINEAR color as the screen shows it, 0..255 a channel.
QColor displayOf(const glm::vec3& linear) {
    const auto channel = [](float v) {
        return static_cast<int>(std::lround(std::clamp(colorcurves::linearToSrgb(std::max(v, 0.0f)), 0.0f, 1.0f) * 255.0f));
    };
    return QColor(channel(linear.x), channel(linear.y), channel(linear.z));
}

/// @p a toward @p b by @p t.
QColor mixed(const QColor& a, const QColor& b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    return QColor::fromRgbF(static_cast<float>(a.redF() + (b.redF() - a.redF()) * t), static_cast<float>(a.greenF() + (b.greenF() - a.greenF()) * t),
                            static_cast<float>(a.blueF() + (b.blueF() - a.blueF()) * t), 1.0f);
}

/// @p c darker by the share @p k (0 black, 1 as it is).
QColor scaled(const QColor& c, double k) {
    return QColor::fromRgbF(static_cast<float>(c.redF() * k), static_cast<float>(c.greenF() * k), static_cast<float>(c.blueF() * k), 1.0f);
}

/// The eye, drawn in @p rect: open (an almond with its pupil) or shut (the lid's line with three
/// lashes), in @p color.
void paintEye(QPainter& p, const QRectF& rect, bool open, const QColor& color) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const double cx = rect.center().x();
    const double cy = rect.center().y();
    const double w = rect.width() * 0.44;
    const double h = rect.height() * 0.30;
    QPen pen(color, 1.4);
    pen.setCapStyle(Qt::RoundCap);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    if (open) {
        QPainterPath almond;
        almond.moveTo(cx - w, cy);
        almond.quadTo(cx, cy - 2.0 * h, cx + w, cy);
        almond.quadTo(cx, cy + 2.0 * h, cx - w, cy);
        p.drawPath(almond);
        p.setBrush(color);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(cx, cy), h * 0.85, h * 0.85);
    } else {
        QPainterPath lid;
        lid.moveTo(cx - w, cy - h * 0.2);
        lid.quadTo(cx, cy + 1.6 * h, cx + w, cy - h * 0.2);
        p.drawPath(lid);
        for (const double t : {-0.55, 0.0, 0.55}) {
            const double x = cx + t * w;
            const double y = cy + h * (0.62 - 0.4 * t * t);
            p.drawLine(QPointF(x, y), QPointF(x + t * 1.6, y + h * 0.9));
        }
    }
    p.restore();
}

} // namespace

// --- The list box ------------------------------------------------------------------------------

/// The QListWidget the rows live in: a Ctrl click TOGGLES a row, a Shift click selects the run of
/// rows from the anchor to it (the list's own, MaterialList::selectRangeTo — Qt's own Shift click
/// would run from the last press it saw, which a row rebuilt or a click in the viewport leaves
/// behind), and a click on a row's eye is the eye's.
class MaterialListView : public QListWidget {
public:
    explicit MaterialListView(MaterialList* owner) : QListWidget(owner), m_owner(owner) {}

protected:
    QItemSelectionModel::SelectionFlags selectionCommand(const QModelIndex& index, const QEvent* event) const override {
        if (event != nullptr && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick)) {
            const auto* mouse = static_cast<const QMouseEvent*>(event);
            if ((mouse->modifiers() & Qt::ControlModifier) || (kShiftToggles && (mouse->modifiers() & Qt::ShiftModifier))) {
                return QItemSelectionModel::Toggle | QItemSelectionModel::Rows;
            }
        }
        return QListWidget::selectionCommand(index, event);
    }
    void mousePressEvent(QMouseEvent* event) override {
        if (onEye(event)) {
            return;
        }
        const QModelIndex index = indexAt(event->position().toPoint());
        if (event->button() == Qt::LeftButton && index.isValid()) {
            const int zone = index.data(kZoneRole).toInt();
            if ((event->modifiers() & Qt::ShiftModifier) && !kShiftToggles) {
                // The run from the anchor; Qt's press, move and release are not this gesture's.
                m_rangePress = true;
                event->accept();
                m_owner->selectRangeTo(zone, (event->modifiers() & Qt::ControlModifier) != 0);
                viewport()->update();
                return;
            }
            m_owner->m_anchor = zone; // (a plain or a Ctrl click: the next run starts here)
        }
        QListWidget::mousePressEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (m_rangePress) {
            m_rangePress = false;
            event->accept();
            return;
        }
        QListWidget::mouseReleaseEvent(event);
    }
    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (onEye(event)) {
            return; // (each click on an eye is one toggle)
        }
        QListWidget::mouseDoubleClickEvent(event);
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        if (!m_rangePress) { // (a Shift press sweeps nothing: its run is made)
            QListWidget::mouseMoveEvent(event);
        }
        viewport()->update(); // (the eye under the pointer is drawn lit)
    }
    void leaveEvent(QEvent* event) override {
        QListWidget::leaveEvent(event);
        viewport()->update();
    }

private:
    /// A left press on a row's eye: the eye toggled, and nothing else (the selection stays).
    bool onEye(QMouseEvent* event) {
        if (event->button() != Qt::LeftButton) {
            return false;
        }
        const QPoint      pos = event->position().toPoint();
        const QModelIndex index = indexAt(pos);
        if (!index.isValid() || !MaterialList::eyeRect(visualRect(index)).contains(pos)) {
            return false;
        }
        event->accept();
        m_owner->toggleMaterialEye(index.data(kZoneRole).toInt());
        return true;
    }

    MaterialList* m_owner;
    bool          m_rangePress = false; // a Shift press is down: its move and release are its own
};

/// Draws a row: the selection's fill (stronger for the ACTIVE material, the one the tab's rows
/// show), the ball, the name, the eye.
class MaterialListDelegate : public QStyledItemDelegate {
public:
    MaterialListDelegate(MaterialList* owner, QObject* parent) : QStyledItemDelegate(parent), m_owner(owner) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        return QSize(QStyledItemDelegate::sizeHint(option, index).width(), kRowHeight);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int  zone = index.data(kZoneRole).toInt();
        const auto& looks = m_owner->m_view.looks;
        const MaterialListLook look = zone >= 0 && static_cast<std::size_t>(zone) < looks.size() ? looks[static_cast<std::size_t>(zone)]
                                                                                                 : MaterialListLook{};
        const bool selected = option.state & QStyle::State_Selected;
        const bool active = selected && zone == m_owner->m_view.zone;
        const bool hover = option.state & QStyle::State_MouseOver;
        const QRect r = option.rect;
        p->save();
        if (active) {
            p->fillRect(r, QColor(0x3d, 0x60, 0x99));
        } else if (selected) {
            p->fillRect(r, QColor(0x31, 0x4d, 0x7a));
        } else if (hover) {
            p->fillRect(r, QColor(0x2a, 0x2c, 0x2e));
        }
        const qreal dpr = p->device() != nullptr ? p->device()->devicePixelRatioF() : 1.0;
        const QPixmap ball = m_owner->ballFor(look, kBallPx, dpr);
        const int     ballX = r.left() + 6;
        const int     ballY = r.top() + (r.height() - kBallPx) / 2;
        if (look.hidden) {
            p->setOpacity(0.4);
        }
        p->drawPixmap(ballX, ballY, ball);
        p->setOpacity(1.0);
        const QRect eye = MaterialList::eyeRect(r);
        const QRect text(ballX + kBallPx + 8, r.top(), eye.left() - (ballX + kBallPx + 8) - 4, r.height());
        p->setPen(look.hidden ? QColor(0x7a, 0x7e, 0x84) : (selected ? QColor(0xff, 0xff, 0xff) : QColor(0xe0, 0xe0, 0xe0)));
        p->setFont(option.font);
        p->drawText(text, Qt::AlignVCenter | Qt::AlignLeft,
                    option.fontMetrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, text.width()));
        // The eye: lit under the pointer.
        const QPoint pointer = m_owner->m_list->viewport()->mapFromGlobal(QCursor::pos());
        const bool   eyeHover = eye.contains(pointer);
        const QColor eyeColor = eyeHover ? QColor(0x5b, 0x87, 0xcc) : (look.hidden ? QColor(0x6c, 0x70, 0x76) : QColor(0xb8, 0xbc, 0xc2));
        paintEye(*p, QRectF(eye), !look.hidden, eyeColor);
        p->restore();
    }

private:
    MaterialList* m_owner;
};

// --- The widget ---------------------------------------------------------------------------------

MaterialList::MaterialList(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("MaterialList"));
    setProperty("testId", QStringLiteral("materials.list"));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(2);

    m_list = new MaterialListView(this);
    m_list->setObjectName(QStringLiteral("MaterialListBox"));
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_list->setItemDelegate(new MaterialListDelegate(this, m_list));
    m_list->setMouseTracking(true);
    m_list->setUniformItemSizes(true);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->setToolTip(tr("The object's materials. Click one to edit it; Ctrl + click to add one to the selection or take it out, "
                          "Shift + click to select every row from the last one clicked to this one — an edit then changes every "
                          "selected material. Drag across rows to select them, Ctrl + A for all. "
                          "The eye hides a material: it is drawn, rendered and clicked nowhere until it is shown again. "
                          "Clicking a surface in the viewport picks the material under the cursor."));
    connect(m_list, &QListWidget::itemSelectionChanged, this, &MaterialList::onListSelectionChanged);
    connect(m_list, &QWidget::customContextMenuRequested, this, &MaterialList::showContextMenu);
    column->addWidget(m_list);

    // The filter row (hidden until the triangle opens it).
    m_filterRow = new QWidget(this);
    auto* filterLayout = new QHBoxLayout(m_filterRow);
    filterLayout->setContentsMargins(0, 0, 0, 0);
    filterLayout->setSpacing(4);
    m_filter = new QLineEdit(m_filterRow);
    m_filter->setObjectName(QStringLiteral("MaterialListFilter"));
    m_filter->setPlaceholderText(tr("Filter by name"));
    m_filter->setClearButtonEnabled(true);
    m_filter->setProperty("inlineEdit", true); // (Esc empties the field, never the viewport's selection)
    m_filter->setProperty("testId", QStringLiteral("materials.listfilter"));
    connect(m_filter, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    m_sort = new QToolButton(m_filterRow);
    m_sort->setObjectName(QStringLiteral("MaterialListSort"));
    m_sort->setText(QStringLiteral("A-Z"));
    m_sort->setCheckable(true);
    m_sort->setToolTip(tr("List the materials by name (off: in the object's own order)"));
    m_sort->setProperty("testId", QStringLiteral("materials.listsort"));
    connect(m_sort, &QToolButton::toggled, this, [this]() {
        m_names.clear(); // (the rows are rebuilt in the other order)
        setView(m_view);
    });
    filterLayout->addWidget(m_filter, 1);
    filterLayout->addWidget(m_sort);
    column->addWidget(m_filterRow);

    // The bottom bar: the filter's triangle at the left, the grip in the middle.
    auto* bar = new QWidget(this);
    auto* barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(0, 0, 0, 0);
    barLayout->setSpacing(0);
    m_filterToggle = new QToolButton(bar);
    m_filterToggle->setObjectName(QStringLiteral("MaterialListFilterToggle"));
    m_filterToggle->setCheckable(true);
    m_filterToggle->setArrowType(Qt::RightArrow);
    m_filterToggle->setAutoRaise(true);
    m_filterToggle->setFixedSize(16, 14);
    m_filterToggle->setToolTip(tr("Filter the list by name, or sort it"));
    m_filterToggle->setProperty("testId", QStringLiteral("materials.listfiltertoggle"));
    connect(m_filterToggle, &QToolButton::toggled, this, [this](bool open) {
        m_filterToggle->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        m_filterRow->setVisible(open);
        if (!open && !m_filter->text().isEmpty()) {
            m_filter->clear(); // (a closed filter keeps no rows out of sight)
        }
        PreferencesManager::instance().setValue(QString::fromLatin1(Constants::PREF_MATERIAL_LIST_FILTER), open ? 1 : 0);
    });
    m_grip = new QWidget(bar);
    m_grip->setObjectName(QStringLiteral("MaterialListGrip"));
    m_grip->setFixedSize(40, 12);
    m_grip->setCursor(Qt::SizeVerCursor);
    m_grip->setToolTip(tr("Drag to show more or fewer rows"));
    m_grip->installEventFilter(this);
    barLayout->addWidget(m_filterToggle);
    barLayout->addStretch(1);
    barLayout->addWidget(m_grip);
    barLayout->addStretch(1);
    barLayout->addSpacing(16); // (as wide as the triangle: the grip stands in the middle)
    column->addWidget(bar);

    bool       ok = false;
    const int  stored = PreferencesManager::instance().getValue(QString::fromLatin1(Constants::PREF_MATERIAL_LIST_ROWS), kDefaultRows).toInt(&ok);
    setRowsShown(ok ? stored : kDefaultRows);
    const bool filterOpen = PreferencesManager::instance().getValue(QString::fromLatin1(Constants::PREF_MATERIAL_LIST_FILTER), 0).toInt() != 0;
    m_filterToggle->setChecked(filterOpen);
    m_filterRow->setVisible(filterOpen);
    setProperty("testValue", 0);
}

void MaterialList::setView(const MaterialView& view) {
    m_view = view;
    const std::vector<std::string> names = view.valid ? view.zones : std::vector<std::string>();
    if (names != m_names) {
        m_names = names;
        m_anchor = -1; // (another object: its runs start afresh)
        const QSignalBlocker blocker(m_list);
        m_list->clear();
        std::vector<int> order(names.size());
        std::iota(order.begin(), order.end(), 0);
        if (m_sort->isChecked()) {
            std::stable_sort(order.begin(), order.end(), [&names](int a, int b) {
                return QString::fromStdString(names[static_cast<std::size_t>(a)])
                           .compare(QString::fromStdString(names[static_cast<std::size_t>(b)]), Qt::CaseInsensitive) < 0;
            });
        }
        for (const int zone : order) {
            auto* item = new QListWidgetItem(QString::fromStdString(names[static_cast<std::size_t>(zone)]), m_list);
            item->setData(kZoneRole, zone);
            item->setToolTip(QString::fromStdString(names[static_cast<std::size_t>(zone)]));
        }
    }
    {
        const QSignalBlocker blocker(m_list);
        m_list->clearSelection();
        for (const int zone : view.selected) {
            if (QListWidgetItem* item = itemOf(zone)) {
                item->setSelected(true);
            }
        }
        if (QListWidgetItem* active = itemOf(view.zone)) {
            m_list->setCurrentItem(active, QItemSelectionModel::NoUpdate);
            m_list->scrollToItem(active);
        }
    }
    // THE ANCHOR follows a material selected alone, however it was (a click in the viewport, a
    // plain click here, a material picked from the context menu); a run of several leaves it.
    if (view.valid && view.selected.size() == 1) {
        m_anchor = view.selected.front();
    }
    if (!view.valid || m_anchor < 0 || static_cast<std::size_t>(m_anchor) >= view.zones.size()) {
        m_anchor = view.valid ? view.zone : -1;
    }
    applyFilter();
    m_list->setEnabled(view.valid);
    setProperty("testValue", static_cast<int>(view.selected.size()));
    m_list->viewport()->update();
}

QListWidgetItem* MaterialList::itemOf(int zone) const {
    for (int row = 0; row < m_list->count(); ++row) {
        QListWidgetItem* item = m_list->item(row);
        if (item->data(kZoneRole).toInt() == zone) {
            return item;
        }
    }
    return nullptr;
}

QList<int> MaterialList::selectedZones() const {
    QList<int> zones;
    for (const QListWidgetItem* item : m_list->selectedItems()) {
        zones.push_back(item->data(kZoneRole).toInt());
    }
    std::sort(zones.begin(), zones.end());
    return zones;
}

void MaterialList::onListSelectionChanged() {
    if (!m_view.valid) {
        return;
    }
    QList<int>             zones = selectedZones();
    const QListWidgetItem* current = m_list->currentItem();
    const int              currentZone = current != nullptr ? current->data(kZoneRole).toInt() : -1;
    if (zones.isEmpty()) {
        // Never none: the last one taken out stays (the tab always shows a material).
        const int keep = currentZone >= 0 ? currentZone : m_view.zone;
        if (keep < 0) {
            return;
        }
        zones.push_back(keep);
    }
    const int active = zones.contains(currentZone) ? currentZone : (zones.contains(m_view.zone) ? m_view.zone : zones.front());
    emit selectionRequested(zones, active);
}

void MaterialList::clickMaterial(int zone) {
    if (m_view.valid && zone >= 0 && static_cast<std::size_t>(zone) < m_view.zones.size()) {
        m_anchor = zone;
        emit selectionRequested({zone}, zone);
    }
}

void MaterialList::shiftClickMaterial(int zone) {
    selectRangeTo(zone, false);
}

void MaterialList::selectRangeTo(int zone, bool add) {
    if (!m_view.valid || zone < 0 || static_cast<std::size_t>(zone) >= m_view.zones.size()) {
        return;
    }
    const int anchor = m_anchor >= 0 ? m_anchor : m_view.zone;
    const QListWidgetItem* from = itemOf(anchor >= 0 ? anchor : zone);
    const QListWidgetItem* to = itemOf(zone);
    if (to == nullptr) {
        return;
    }
    const int a = from != nullptr ? m_list->row(from) : m_list->row(to);
    const int b = m_list->row(to);
    QList<int> zones;
    if (add) {
        for (const int z : m_view.selected) {
            zones.push_back(z);
        }
    }
    for (int row = std::min(a, b); row <= std::max(a, b); ++row) {
        const QListWidgetItem* item = m_list->item(row);
        const int              z = item->data(kZoneRole).toInt();
        if ((!item->isHidden() || z == zone) && !zones.contains(z)) {
            zones.push_back(z); // (a row the filter keeps out of sight is no part of the run)
        }
    }
    std::sort(zones.begin(), zones.end());
    emit selectionRequested(zones, zone); // (the anchor stays: the next run starts where this one did)
}

void MaterialList::ctrlClickMaterial(int zone) {
    if (!m_view.valid || zone < 0 || static_cast<std::size_t>(zone) >= m_view.zones.size()) {
        return;
    }
    m_anchor = zone;
    QList<int> zones;
    for (const int z : m_view.selected) {
        zones.push_back(z);
    }
    int active = zone;
    if (zones.contains(zone)) {
        if (zones.size() == 1) {
            return; // (never none)
        }
        zones.removeAll(zone);
        active = zone == m_view.zone ? zones.front() : m_view.zone;
    } else {
        zones.push_back(zone);
        std::sort(zones.begin(), zones.end());
    }
    emit selectionRequested(zones, active);
}

void MaterialList::toggleMaterialEye(int zone) {
    if (!m_view.valid || zone < 0 || static_cast<std::size_t>(zone) >= m_view.looks.size()) {
        return;
    }
    const bool hide = !m_view.looks[static_cast<std::size_t>(zone)].hidden;
    // On a selected row the eye is every selected material's; on another row, its own.
    const bool inSelection = std::find(m_view.selected.begin(), m_view.selected.end(), zone) != m_view.selected.end();
    QList<int> zones;
    if (inSelection) {
        for (const int z : m_view.selected) {
            zones.push_back(z);
        }
    } else {
        zones.push_back(zone);
    }
    emit visibilityRequested(zones, hide);
}

void MaterialList::selectAllMaterials(int /*unused*/) {
    if (!m_view.valid || m_view.zones.empty()) {
        return;
    }
    QList<int> zones;
    for (std::size_t i = 0; i < m_view.zones.size(); ++i) {
        zones.push_back(static_cast<int>(i));
    }
    emit selectionRequested(zones, m_view.zone >= 0 ? m_view.zone : 0);
}

QRect MaterialList::eyeRect(const QRect& row) {
    return QRect(row.right() - kEyePx - 6, row.top() + (row.height() - kEyePx) / 2, kEyePx, kEyePx);
}

QPixmap MaterialList::ballFor(const MaterialListLook& look, int px, qreal dpr) {
    const QColor  base = displayOf(look.color);
    const int     metal = static_cast<int>(std::lround(std::clamp(look.metalness, 0.0f, 1.0f) * 20.0f));
    const int     rough = static_cast<int>(std::lround(std::clamp(look.roughness, 0.0f, 1.0f) * 20.0f));
    const int     size = static_cast<int>(std::lround(px * dpr));
    const BallKey key{base.red(), base.green(), base.blue(), metal, rough, size};
    if (const auto it = m_balls.find(key); it != m_balls.end()) {
        return it->second;
    }
    if (m_balls.size() > 512) {
        m_balls.clear(); // (a scrub of a color makes a ball a step: the cache is let go now and then)
    }
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing, true);
        const double m = metal / 20.0;
        const double r = rough / 20.0;
        const double s = static_cast<double>(size);
        // A ball lit from the upper left: its highlight white for a dielectric, the color's own
        // for a metal, broad and soft as the surface is rough; its far side in shade (deeper for
        // a metal, which reflects a dark room there).
        QRadialGradient g(QPointF(0.36 * s, 0.32 * s), 0.72 * s, QPointF(0.34 * s, 0.30 * s));
        const QColor highlight = mixed(base, Qt::white, (1.0 - m) * (0.20 + 0.55 * (1.0 - r)) + m * 0.35 * (1.0 - r));
        g.setColorAt(0.0, highlight);
        g.setColorAt(0.10 + 0.30 * r, mixed(base, highlight, 0.25));
        g.setColorAt(0.62, base);
        g.setColorAt(1.0, scaled(base, 0.32 - 0.18 * m));
        p.setPen(QPen(QColor(0, 0, 0, 110), std::max(1.0, dpr)));
        p.setBrush(g);
        const double inset = std::max(1.0, dpr);
        p.drawEllipse(QRectF(inset * 0.5, inset * 0.5, s - inset, s - inset));
    }
    QPixmap ball = QPixmap::fromImage(image);
    ball.setDevicePixelRatio(dpr);
    m_balls.emplace(key, ball);
    return ball;
}

void MaterialList::setRowsShown(int rows) {
    m_rows = std::clamp(rows, kLeastRows, kMostRows);
    m_list->setFixedHeight(m_rows * kRowHeight + 2 * m_list->frameWidth());
}

void MaterialList::applyFilter() {
    const QString wanted = m_filter->text().trimmed();
    for (int row = 0; row < m_list->count(); ++row) {
        QListWidgetItem* item = m_list->item(row);
        item->setHidden(!wanted.isEmpty() && !item->text().contains(wanted, Qt::CaseInsensitive));
    }
}

void MaterialList::showContextMenu(const QPoint& pos) {
    if (!m_view.valid) {
        return;
    }
    QMenu menu(this);
    QAction* all = menu.addAction(tr("Select All"));
    menu.addSeparator();
    QAction* showAll = menu.addAction(tr("Show All"));
    QAction* hideSelected = menu.addAction(tr("Hide Selected"));
    QAction* only = menu.addAction(tr("Show Only Selected"));
    QAction* picked = menu.exec(m_list->viewport()->mapToGlobal(pos));
    QList<int> selected;
    for (const int z : m_view.selected) {
        selected.push_back(z);
    }
    QList<int> others;
    QList<int> every;
    for (std::size_t i = 0; i < m_view.zones.size(); ++i) {
        every.push_back(static_cast<int>(i));
        if (!selected.contains(static_cast<int>(i))) {
            others.push_back(static_cast<int>(i));
        }
    }
    if (picked == all) {
        selectAllMaterials();
    } else if (picked == showAll) {
        emit visibilityRequested(every, false);
    } else if (picked == hideSelected) {
        emit visibilityRequested(selected, true);
    } else if (picked == only) {
        emit visibilityRequested(selected, false);
        emit visibilityRequested(others, true);
    }
}

bool MaterialList::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_grip) {
        switch (event->type()) {
        case QEvent::Paint: {
            // The grip: two rows of dots, as a resize handle is drawn.
            QPainter p(m_grip);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0x80, 0x84, 0x8a));
            const double cx = m_grip->width() / 2.0;
            for (int i = -2; i <= 2; ++i) {
                for (const double y : {4.0, 8.0}) {
                    p.drawEllipse(QPointF(cx + i * 4.0, y), 1.0, 1.0);
                }
            }
            return true;
        }
        case QEvent::MouseButtonPress: {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::LeftButton) {
                m_gripDragging = true;
                m_gripStartY = static_cast<int>(mouse->globalPosition().y());
                m_gripStartRows = m_rows;
                return true;
            }
            break;
        }
        case QEvent::MouseMove:
            if (m_gripDragging) {
                const auto* mouse = static_cast<QMouseEvent*>(event);
                const int   dy = static_cast<int>(mouse->globalPosition().y()) - m_gripStartY;
                setRowsShown(m_gripStartRows + static_cast<int>(std::lround(static_cast<double>(dy) / kRowHeight)));
                return true;
            }
            break;
        case QEvent::MouseButtonRelease:
            if (m_gripDragging) {
                m_gripDragging = false;
                PreferencesManager::instance().setValue(QString::fromLatin1(Constants::PREF_MATERIAL_LIST_ROWS), m_rows);
                return true;
            }
            break;
        default:
            break;
        }
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace pose
