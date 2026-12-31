// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/*
 * The Scene panel (scenepanel.h has what it is). This file, top to bottom:
 *
 *   1. what a row carries (the item data roles) and the colors;
 *   2. SceneTree — a QTreeWidget that draws its own rows and branch arrows, takes clicks on the
 *      two switch columns as switches, and makes the mouse's SELECTION and a row's DRAG itself, in
 *      its own mouse handlers (THE SELECTION and THE DRAG below);
 *   3. SceneRowDelegate — the name with the kind's icon, the eye, the picture; the name's editor;
 *   4. ScenePanel — the rows made from the outline, the selection mirrored both ways, every edit
 *      handed to the viewport, the test slots.
 *
 * THREE COLUMNS: 0 the name (with the tree's indentation and the icon), 1 the eye, 2 the picture.
 *
 * THE ROWS: the COLLECTIONS are the tree's top level, every one beside the others (collections are
 * flat: sceneoutline.h), the first collection first; under each, its objects; under a figure, the
 * hair fitted onto her and her bones.
 *
 * THE DRAG IS MADE BY HAND - a press on a row's name, a move past the platform's drag distance, a
 * release - and NOT by Qt's drag and drop. Qt's runs the operating system's own drag loop
 * (QDrag::exec), which no test can drive and which, in this window, did not deliver a drop at all
 * (the first build of the panel: found by the first real mouse). Made here, the same handlers a
 * real mouse reaches are reached by the scripted tests' synthesized mouse events (dragRowOnto and
 * its two siblings), a rebuild of the rows in the middle of a drag costs nothing (the dragged row
 * is remembered by its KEY), and the drop's rules are in one place (dropPlace):
 *   - an OBJECT dropped on a collection's row, or below the last row, goes INTO that collection,
 *     last; dropped on another object's row it goes before or after it (by the half of the row the
 *     pointer is in) - in a sorted view, into that object's collection;
 *   - a COLLECTION is moved among the collections: before or after the one the pointer is over
 *     (never before the first, which stays first; never into another).
 * Esc ends a drag with nothing moved. Near the top or bottom edge the list scrolls. A drag that
 * begins on a SELECTED row takes every selected row of its kind (objects, or collections) along,
 * in the order they are listed.
 *
 * THE SELECTION IS SEVERAL ROWS, made as a file browser makes it — and by the panel's own rules
 * (ScenePanel::pressSelect), not the view's: Qt's Shift range runs from the last press IT saw,
 * which a rebuild of the rows or a click in the viewport leaves stale.
 *   - a click selects one row alone; Ctrl + click adds a row or takes it out; Shift + click
 *     selects the rows from the ANCHOR (the row last clicked alone or with Ctrl, or what the
 *     viewport selected) to the row clicked, Ctrl + Shift adds that run; a click on nothing
 *     clears; a press on a row that is selected among others keeps them (it may become their
 *     drag) and selects it alone at the release;
 *   - THE SCENE'S SELECTION IS ONE THING, and follows the PRIMARY row: the current row if it is
 *     selected, else the first selected. The other selected rows are the panel's own — what its
 *     drag, its switches, its menu and Delete act on TOGETHER;
 *   - BONE ROWS ARE THE SCENE'S JOINTS, exactly: several bone rows of one figure are her joint
 *     group (what Shift + click makes in the viewport), read back from the scene after every
 *     edit — a bone of the face shows as the head, a finger's joint joins no group;
 *   - a selection made in the viewport or a tab replaces the panel's.
 * ScenePanel::onSelectionEdited takes the rows to the scene, ScenePanel::syncSelection the scene
 * to the rows.
 *
 * A ROW IS KNOWN ACROSS A REBUILD BY ITS KEY ("c<id>" a collection, "m<serial>" a model,
 * "l<index>" / "k<index>" a light / a camera, "b<serial>:<bone>" a bone): which rows are open is
 * kept by key, so a list that changes under the panel — an import, a delete, an undo — leaves the
 * tree as the user had it.
 */

#include "scenepanel.h"

#include "constants.h"
#include "menupickerbutton.h"
#include "preferencesmanager.h"
#include "sceneicons.h"
#include "viewportwidget.h"

#include <QAction>
#include <QApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPersistentModelIndex>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <map>

namespace pose {

namespace {

// ---- 1. what a row carries -------------------------------------------------------------------------

enum Role {
    RoleKind = Qt::UserRole + 1, // an OutlineKind as a number
    RoleId,                      // a collection's id; a model's, light's, camera's index; a bone's FIGURE (a model index)
    RoleBone,                    // a bone's index; -1 for every other row
    RoleHiddenViewport,          // its own switches
    RoleHiddenRender,
    RoleUnselectable,            // … and its third: no click in the viewport selects it
    RoleDimViewport,             // hidden from above
    RoleDimRender,
    RoleDimSelect,               // not selectable, by its collection or its figure
    RoleDetail,                  // a light's kind
    RoleActive,                  // the camera looked through
    RoleKey,                     // what the row is known by across a rebuild
    RoleSerial,                  // a model's serial (a bone's: its figure's)
    RoleOrder,                   // its place in its collection (the user's order)
    RoleBonesBuilt               // a figure's bones have been made under it
};

constexpr int kNameColumn = 0;
constexpr int kEyeColumn = 1;
constexpr int kSelectColumn = 2;
constexpr int kRenderColumn = 3;

/// The switch a switch column stands for.
OutlineSwitch switchOfColumn(int column) {
    return column == kRenderColumn ? OutlineSwitch::Render
                                   : column == kSelectColumn ? OutlineSwitch::Select : OutlineSwitch::Viewport;
}

constexpr int kRowHeight = 22;
constexpr int kSwitchWidth = 24;
constexpr int kIconSize = 16;
constexpr int kIconGap = 5;

const QColor kRowSelected(0x31, 0x4d, 0x7a);
const QColor kRowHover(0x2a, 0x2c, 0x2e);
const QColor kText(0xe0, 0xe0, 0xe0);
const QColor kTextBone(0xb8, 0xbc, 0xc2);
const QColor kTextHidden(0x8a, 0x8e, 0x94);
const QColor kIconHidden(0x7a, 0x7e, 0x84);
const QColor kSwitchOn(0xb8, 0xbc, 0xc2);
const QColor kSwitchOff(0x6c, 0x70, 0x76);
const QColor kSwitchDimmed(0x56, 0x5a, 0x60);
const QColor kAccent(0x5b, 0x87, 0xcc);
const QColor kArrow(0x9a, 0xa0, 0xa6);

OutlineKind kindOf(const QTreeWidgetItem* row) {
    return static_cast<OutlineKind>(row->data(kNameColumn, RoleKind).toInt());
}
int idOf(const QTreeWidgetItem* row) { return row->data(kNameColumn, RoleId).toInt(); }
int boneOf(const QTreeWidgetItem* row) { return row->data(kNameColumn, RoleBone).toInt(); }
QString keyOf(const QTreeWidgetItem* row) { return row->data(kNameColumn, RoleKey).toString(); }

bool isCollection(const QTreeWidgetItem* row) { return row && kindOf(row) == OutlineKind::Collection; }
bool isFirstCollection(const QTreeWidgetItem* row) { return isCollection(row) && idOf(row) == kRootCollection; }

/// A row that has a place of its own in the outline: a collection (among the collections), or an
/// object that is no hair (in its collection; a hair goes with its figure).
bool isPlaced(const QTreeWidgetItem* row) {
    if (!row) {
        return false;
    }
    const OutlineKind kind = kindOf(row);
    return kind != OutlineKind::Bone && kind != OutlineKind::Hair;
}

/// Whether a row has the two switches (a bone has none) and the render one (a camera is never in
/// a picture, so it has the eye alone).
bool hasSwitches(const QTreeWidgetItem* row) { return row && kindOf(row) != OutlineKind::Bone; }
bool hasRenderSwitch(const QTreeWidgetItem* row) {
    return hasSwitches(row) && kindOf(row) != OutlineKind::Camera;
}

/// The rank a kind is listed at when the rows are sorted by kind.
int kindRank(OutlineKind kind) {
    switch (kind) {
    case OutlineKind::Collection: return 0;
    case OutlineKind::Figure: return 1;
    case OutlineKind::Object: return 2;
    case OutlineKind::Null: return 3;
    case OutlineKind::Splat: return 4;
    case OutlineKind::Hair: return 5;
    case OutlineKind::Light: return 6;
    case OutlineKind::Camera: return 7;
    case OutlineKind::Bone: return 8;
    }
    return 9;
}

QString itemKey(const OutlineItem& item) {
    switch (item.kind) {
    case OutlineKind::Collection: return QStringLiteral("c%1").arg(item.id);
    case OutlineKind::Light: return QStringLiteral("l%1").arg(item.id);
    case OutlineKind::Camera: return QStringLiteral("k%1").arg(item.id);
    default: return QStringLiteral("m%1").arg(item.serial);
    }
}

} // namespace

// ---- 2. the tree -----------------------------------------------------------------------------------

class SceneTree : public QTreeWidget {
public:
    explicit SceneTree(ScenePanel* panel) : QTreeWidget(panel), m_panel(panel) {
        setObjectName(QStringLiteral("SceneTree"));
        setColumnCount(4);
        setHeaderHidden(true);
        header()->setStretchLastSection(false);
        header()->setMinimumSectionSize(kSwitchWidth);
        header()->setSectionResizeMode(kNameColumn, QHeaderView::Stretch);
        header()->setSectionResizeMode(kEyeColumn, QHeaderView::Fixed);
        header()->setSectionResizeMode(kSelectColumn, QHeaderView::Fixed);
        header()->setSectionResizeMode(kRenderColumn, QHeaderView::Fixed);
        header()->resizeSection(kEyeColumn, kSwitchWidth);
        header()->resizeSection(kSelectColumn, kSwitchWidth);
        header()->resizeSection(kRenderColumn, kSwitchWidth);
        setIndentation(14);
        setUniformRowHeights(true);
        setSelectionMode(QAbstractItemView::ExtendedSelection);
        setSelectionBehavior(QAbstractItemView::SelectRows);
        setExpandsOnDoubleClick(false);
        setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::DoubleClicked);
        // No drag and drop of Qt's: a row's drag is made in the mouse handlers below (THE DRAG, in
        // the file comment).
        setDragEnabled(false);
        setAcceptDrops(false);
        setDragDropMode(QAbstractItemView::NoDragDrop);
        setDropIndicatorShown(false);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setContextMenuPolicy(Qt::CustomContextMenu);
        setMouseTracking(true);
        viewport()->setMouseTracking(true);
        m_dragScroll.setInterval(40);
        QObject::connect(&m_dragScroll, &QTimer::timeout, this, [this]() { scrollWhileDragging(); });
    }

    bool editing() const { return state() == QAbstractItemView::EditingState; }
    bool dragging() const { return m_dragging; }

    /// A drag in flight ended with nothing moved (Esc, a rebuild that took the row away).
    void cancelDrag() {
        const bool was = m_dragging;
        m_pressKey.clear();
        m_dragging = false;
        m_dropRow = QPersistentModelIndex();
        m_dragScroll.stop();
        if (was) {
            viewport()->unsetCursor();
            viewport()->update();
        }
    }

    QPersistentModelIndex hoverIndex() const { return m_hover; }

    QTreeWidgetItem* rowFromIndex(const QModelIndex& index) const { return itemFromIndex(index); }
    QModelIndex      indexOfRow(QTreeWidgetItem* row, int column = 0) const { return indexFromItem(row, column); }

protected:
    /// The mouse's selection is the panel's own (THE SELECTION, in the file comment): the view
    /// makes none of it. (The keyboard's stays the view's.)
    QItemSelectionModel::SelectionFlags selectionCommand(const QModelIndex& index, const QEvent* event) const override {
        if (event) {
            switch (event->type()) {
            case QEvent::MouseButtonPress:
            case QEvent::MouseButtonRelease:
            case QEvent::MouseButtonDblClick:
            case QEvent::MouseMove: return QItemSelectionModel::NoUpdate;
            default: break;
            }
        }
        return QTreeWidget::selectionCommand(index, event);
    }

    void mousePressEvent(QMouseEvent* event) override {
        const QPoint      at = event->position().toPoint();
        const QModelIndex index = indexAt(at);
        const bool        left = event->button() == Qt::LeftButton;
        if (left && index.isValid() && index.column() != kNameColumn) {
            // A switch: turned over, and nothing else — the selection stays where it is.
            m_panel->toggleSwitch(itemFromIndex(index), switchOfColumn(index.column()));
            event->accept();
            return;
        }
        const Qt::KeyboardModifiers held = event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);
        QTreeWidgetItem*            pressed = index.isValid() ? itemFromIndex(index) : nullptr;
        const bool                  wasOpen = pressed && pressed->isExpanded();
        QTreeWidget::mousePressEvent(event); // (the current row, the arrow, the editor's close)
        // A press on the ARROW before a row's name opened or closed it, and selects nothing. (No
        // handler of the panel's rebuilds the rows on a row's opening: the row is still there.)
        const bool onArrow = pressed && pressed->isExpanded() != wasOpen;
        const bool plain = left && pressed && !onArrow && !held;
        cancelDrag();
        if (!onArrow) {
            m_panel->pressSelect(pressed, left, held);
        }
        // What the press made of the selection goes to the scene. A plain click on a row means
        // "select this" even where the rows selected did not change (the scene's selection may be
        // a joint of the figure whose row it is).
        m_panel->onSelectionEdited(plain);
        // The press that may become a drag: a plain one, on a selected row that can be moved. (The
        // row is asked for again: selecting it may have rebuilt the rows.)
        if (plain) {
            QTreeWidgetItem* row = itemAt(at);
            if (row && row->isSelected() && (row->flags() & Qt::ItemIsDragEnabled) && !editing()) {
                m_pressKey = keyOf(row);
                m_pressAt = at;
            }
        }
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        const bool    left = event->button() == Qt::LeftButton;
        const bool    drop = m_dragging && left;
        const QString key = m_pressKey;
        const QPoint  at = event->position().toPoint();
        if (left) {
            cancelDrag(); // (the indicator and the cursor go whatever the drop makes of it)
        }
        QTreeWidget::mouseReleaseEvent(event);
        if (drop) {
            QTreeWidgetItem*              target = nullptr;
            int                           where = 0;
            const QList<QTreeWidgetItem*> dragged = m_panel->dragRowsFor(key);
            m_panel->releaseSelect(nullptr); // (a drag's release selects nothing)
            if (!dragged.isEmpty() && dropPlace(dragged, at, target, where)) {
                m_panel->dropRows(dragged, m_panel->rowByKey(key), target, where);
            }
        } else if (left) {
            m_panel->releaseSelect(itemAt(at));
        }
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        const QModelIndex index = indexAt(event->position().toPoint());
        if (index.isValid() && index.column() != kNameColumn) {
            if (event->button() == Qt::LeftButton) { // (a quick second click on a switch: over again)
                m_panel->toggleSwitch(itemFromIndex(index), switchOfColumn(index.column()));
            }
            event->accept();
            return;
        }
        QTreeWidget::mouseDoubleClickEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        const QPoint at = event->position().toPoint();
        if (event->buttons() & Qt::LeftButton) {
            // The button is down: the move is a drag's or nothing's. (Never the base class's: it
            // would sweep the selection along under the pointer, selecting every row - every
            // joint - it crosses.)
            if (!m_pressKey.isEmpty() && !m_dragging &&
                (at - m_pressAt).manhattanLength() >= QApplication::startDragDistance()) {
                m_dragging = true;
            }
            if (m_dragging) {
                m_dragAt = at;
                updateDrop();
                const int edge = kRowHeight;
                if (at.y() < edge || at.y() > viewport()->height() - edge) {
                    if (!m_dragScroll.isActive()) {
                        m_dragScroll.start();
                    }
                } else {
                    m_dragScroll.stop();
                }
            }
            event->accept();
            return;
        }
        if (m_dragging || !m_pressKey.isEmpty()) {
            cancelDrag(); // (the release never came: the button is up)
        }
        setHover(indexAt(at));
        QTreeWidget::mouseMoveEvent(event);
    }

    void leaveEvent(QEvent* event) override {
        setHover(QModelIndex());
        QTreeWidget::leaveEvent(event);
    }

    void keyPressEvent(QKeyEvent* event) override {
        if (event->key() == Qt::Key_Escape && m_dragging) {
            cancelDrag();
            event->accept();
            return;
        }
        if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) && !editing()) {
            m_panel->deleteCurrent();
            event->accept();
            return;
        }
        QTreeWidget::keyPressEvent(event);
        m_panel->onSelectionEdited(false); // (the arrow keys, Shift + arrows, Ctrl + A: the view's own)
    }

    void paintEvent(QPaintEvent* event) override {
        QTreeWidget::paintEvent(event);
        if (!m_dropRow.isValid()) {
            return;
        }
        // Where the dragged row would go: a frame round the collection it would go INTO, a line
        // between the rows it would go between (below a collection: below everything showing in it).
        QPainter painter(viewport());
        painter.setRenderHint(QPainter::Antialiasing, false);
        QRect row = visualRect(m_dropRow);
        row.setLeft(m_dropWhere == 0 || isCollection(itemFromIndex(m_dropRow)) ? 2 : row.left() - 2);
        row.setRight(viewport()->width() - 2);
        painter.setPen(QPen(kAccent, 2));
        if (m_dropWhere == 0) {
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(row.adjusted(1, 1, -1, -1));
        } else {
            int y = row.top();
            if (m_dropWhere > 0) {
                QTreeWidgetItem* last = itemFromIndex(m_dropRow);
                while (last && last->isExpanded() && last->childCount() > 0) {
                    last = last->child(last->childCount() - 1);
                }
                y = last ? visualRect(indexFromItem(last)).bottom() + 1 : row.bottom() + 1;
            }
            painter.drawLine(row.left(), y, row.right(), y);
        }
    }

    // -- the rows' own look ---------------------------------------------------------------------------

    void drawRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        // The whole row's ground — under the indentation too — then the cells.
        const QModelIndex first = index.siblingAtColumn(kNameColumn);
        const bool selected = selectionModel() && selectionModel()->isSelected(first);
        const bool hovered = m_hover.isValid() && QModelIndex(m_hover).siblingAtColumn(kNameColumn) == first;
        if (selected || hovered) {
            painter->fillRect(QRect(0, option.rect.top(), viewport()->width(), option.rect.height()),
                              selected ? kRowSelected : kRowHover);
        }
        // (The cells are the delegate's, the arrow drawBranches's: the style paints nothing of a row.)
        QStyleOptionViewItem cell = option;
        cell.state &= ~QStyle::State_Selected;
        for (int column = 0; column < columnCount(); ++column) {
            const QModelIndex at = index.siblingAtColumn(column);
            cell.rect = visualRect(at);
            cell.rect.setTop(option.rect.top());
            cell.rect.setHeight(option.rect.height());
            if (column == kNameColumn) {
                QRect branches(0, cell.rect.top(), cell.rect.left(), cell.rect.height());
                drawBranches(painter, branches, at);
            }
            itemDelegate()->paint(painter, cell, at);
        }
    }

    void drawBranches(QPainter* painter, const QRect& rect, const QModelIndex& index) const override {
        if (!model()->hasChildren(index)) {
            return;
        }
        const int   step = indentation();
        const QRect arrow(rect.right() - step + 1, rect.top(), step, rect.height());
        sceneicons::paintBranchArrow(*painter, QRectF(arrow), isExpanded(index), kArrow);
    }

private:
    void setHover(const QModelIndex& index) {
        if (QPersistentModelIndex(index) == m_hover) {
            return;
        }
        m_hover = index;
        viewport()->update();
    }

    /// The drop indicator and the pointer's shape made what a release HERE would do.
    void updateDrop() {
        QTreeWidgetItem*              target = nullptr;
        int                           where = 0;
        const QList<QTreeWidgetItem*> dragged = m_panel->dragRowsFor(m_pressKey);
        if (dragged.isEmpty()) {
            cancelDrag(); // (its row went while it was dragged: a delete, an undo)
            return;
        }
        if (dropPlace(dragged, m_dragAt, target, where)) {
            m_dropRow = indexFromItem(target);
            m_dropWhere = where;
            viewport()->setCursor(Qt::DragMoveCursor);
        } else {
            m_dropRow = QPersistentModelIndex();
            viewport()->setCursor(Qt::ForbiddenCursor);
        }
        viewport()->update();
    }

    /// Near the top or the bottom edge, a drag scrolls the list (a step a tick).
    void scrollWhileDragging() {
        if (!m_dragging || !verticalScrollBar()) {
            m_dragScroll.stop();
            return;
        }
        const int edge = kRowHeight;
        const int step = verticalScrollBar()->singleStep();
        if (m_dragAt.y() < edge) {
            verticalScrollBar()->setValue(verticalScrollBar()->value() - step);
        } else if (m_dragAt.y() > viewport()->height() - edge) {
            verticalScrollBar()->setValue(verticalScrollBar()->value() + step);
        }
        updateDrop();
    }

    /// The collection row @p row is, or lies in (a bone's, a hair's: its figure's); null for none.
    static QTreeWidgetItem* collectionRowOf(QTreeWidgetItem* row) {
        while (row && !isCollection(row)) {
            row = row->parent();
        }
        return row;
    }

    /// Where a release at @p at would put the rows @p rows (one, or the selected rows of one
    /// kind — ScenePanel::dragRowsFor): @p where 0 = INTO @p target (a collection, last), -1 / +1
    /// = before / after @p target among its neighbours. False where they cannot go, or (one row)
    /// would go where it is. The rules are THE DRAG's, in the file comment.
    bool dropPlace(const QList<QTreeWidgetItem*>& rows, const QPoint& at, QTreeWidgetItem*& target, int& where) const {
        QTreeWidgetItem* dragged = rows.isEmpty() ? nullptr : rows.first();
        if (!dragged || !(dragged->flags() & Qt::ItemIsDragEnabled) || !viewport()->rect().contains(at)) {
            return false;
        }
        const bool one = rows.size() == 1;
        const auto elsewhere = [&rows](QTreeWidgetItem* collection) { // some row is not in it yet
            for (QTreeWidgetItem* row : rows) {
                if (row->parent() != collection) {
                    return true;
                }
            }
            return false;
        };
        QTreeWidgetItem* under = itemAt(at);
        const int        collections = topLevelItemCount();
        if (collections == 0) {
            return false;
        }
        const auto upperHalf = [this, &at](QTreeWidgetItem* row) {
            const QRect rect = visualRect(indexFromItem(row));
            return at.y() - rect.top() < rect.height() / 2;
        };
        if (isCollection(dragged)) {
            // Among the collections: beside the one the pointer is over (on its own row: by the
            // half; anywhere in what it holds: after it), after the last below the rows.
            QTreeWidgetItem* over = under ? collectionRowOf(under) : topLevelItem(collections - 1);
            if (!over || rows.contains(over)) {
                return false;
            }
            target = over;
            where = (under == over && !isFirstCollection(over) && upperHalf(over)) ? -1 : 1;
            if (!one) {
                return true;
            }
            // (Where it is already: nothing to do.)
            const int from = indexOfTopLevelItem(dragged);
            const int to = indexOfTopLevelItem(over) + (where > 0 ? 1 : 0);
            return to != from && to != from + 1;
        }
        if (!under) {
            // Below the last row: into the last collection, last.
            target = topLevelItem(collections - 1);
            where = 0;
            return m_panel->manualOrder() || elsewhere(target);
        }
        if (isCollection(under)) {
            target = under;
            where = 0;
            return m_panel->manualOrder() || elsewhere(target);
        }
        // An object's row (a hair's or a bone's: its figure's).
        QTreeWidgetItem* row = under;
        while (row && !isPlaced(row)) {
            row = row->parent();
        }
        if (!row || rows.contains(row) || !isCollection(row->parent())) {
            return false;
        }
        if (!m_panel->manualOrder()) {
            // A sorted view has no "between": the drop is into that row's collection.
            target = row->parent();
            where = 0;
            return elsewhere(target);
        }
        target = row;
        where = (row == under && upperHalf(row)) ? -1 : 1;
        if (one && dragged->parent() == row->parent()) { // (where it is already: nothing to do)
            const int from = row->parent()->indexOfChild(dragged);
            const int to = row->parent()->indexOfChild(row) + (where > 0 ? 1 : 0);
            return to != from && to != from + 1;
        }
        return true;
    }

    ScenePanel*           m_panel = nullptr;
    QPersistentModelIndex m_hover;
    QPersistentModelIndex m_dropRow;   // a drag in flight: the row a release would drop at …
    int                   m_dropWhere = 0; // … into it (0), before it (-1), after it (+1)
    QString               m_pressKey;      // the key of the row the left button went down on (empty: none to drag)
    QPoint                m_pressAt;       // where it went down
    QPoint                m_dragAt;        // where the pointer is, while dragging
    bool                  m_dragging = false;
    QTimer                m_dragScroll;    // the list scrolled while the pointer is at an edge
};

// ---- 3. the cells ----------------------------------------------------------------------------------

class SceneRowDelegate : public QStyledItemDelegate {
public:
    explicit SceneRowDelegate(SceneTree* tree) : QStyledItemDelegate(tree), m_tree(tree) {}

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& index) const override {
        return QSize(index.column() == kNameColumn ? 80 : kSwitchWidth, kRowHeight);
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const QModelIndex first = index.siblingAtColumn(kNameColumn);
        const auto        kind = static_cast<OutlineKind>(first.data(RoleKind).toInt());
        const bool        hiddenViewport = first.data(RoleHiddenViewport).toBool();
        const bool        hiddenRender = first.data(RoleHiddenRender).toBool();
        const bool        dimViewport = first.data(RoleDimViewport).toBool();
        const bool        dimRender = first.data(RoleDimRender).toBool();
        const bool        unselectable = first.data(RoleUnselectable).toBool();
        const bool        dimSelect = first.data(RoleDimSelect).toBool();
        const bool        active = first.data(RoleActive).toBool();
        const QRect       rect = option.rect;

        painter->save();
        painter->setClipRect(rect);
        if (index.column() == kNameColumn) {
            const bool gone = hiddenViewport || dimViewport;
            QColor     iconColor = sceneicons::kindColor(kind);
            if (gone) {
                iconColor = kIconHidden;
            } else if (active) {
                iconColor = kAccent;
            }
            const QRectF icon(rect.left() + 2, rect.top() + (rect.height() - kIconSize) / 2.0, kIconSize, kIconSize);
            sceneicons::paintKind(*painter, icon, kind, first.data(RoleDetail).toInt(), iconColor);

            QFont font = option.font;
            font.setBold(active || kind == OutlineKind::Collection);
            painter->setFont(font);
            painter->setPen(gone ? kTextHidden : (kind == OutlineKind::Bone ? kTextBone : kText));
            const QRect text(rect.left() + 2 + kIconSize + kIconGap, rect.top(),
                             rect.width() - (2 + kIconSize + kIconGap) - 2, rect.height());
            const QFontMetrics metrics(font);
            painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft,
                              metrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, text.width()));
        } else if (kind != OutlineKind::Bone && !(index.column() == kRenderColumn && kind == OutlineKind::Camera)) {
            const bool forRender = index.column() == kRenderColumn;
            const bool forSelect = index.column() == kSelectColumn;
            const bool hidden = forRender ? hiddenRender : (forSelect ? unselectable : hiddenViewport);
            const bool dimmed = forRender ? dimRender : (forSelect ? dimSelect : dimViewport);
            const bool hovered = QPersistentModelIndex(index) == m_tree->hoverIndex();
            QColor     color = hidden ? kSwitchOff : (dimmed ? kSwitchDimmed : kSwitchOn);
            if (hovered) {
                color = kAccent;
            }
            const QRectF glyph(rect.left() + (rect.width() - kIconSize) / 2.0,
                               rect.top() + (rect.height() - kIconSize) / 2.0, kIconSize, kIconSize);
            if (forRender) {
                sceneicons::paintRender(*painter, glyph, !hidden, color);
            } else if (forSelect) {
                sceneicons::paintSelect(*painter, glyph, !hidden, color);
            } else {
                sceneicons::paintEye(*painter, glyph, !hidden, color);
            }
        }
        painter->restore();
    }

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex& index) const override {
        if (index.column() != kNameColumn) {
            return nullptr;
        }
        auto* editor = new QLineEdit(parent);
        editor->setObjectName(QStringLiteral("SceneNameEditor"));
        editor->setFrame(false);
        editor->setMaxLength(120);
        return editor;
    }

    void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option, const QModelIndex&) const override {
        QRect rect = option.rect;
        rect.setLeft(rect.left() + kIconSize + kIconGap - 1); // (the icon stays in view while the name is typed)
        editor->setGeometry(rect.adjusted(0, 1, -1, -1));
    }

private:
    SceneTree* m_tree = nullptr;
};

// ---- 4. the panel ----------------------------------------------------------------------------------

ScenePanel::ScenePanel(ViewportWidget* viewport, QWidget* parent) : QWidget(parent), m_viewport(viewport) {
    setObjectName(QStringLiteral("ScenePanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty("testId", QStringLiteral("scene.panel"));
    setMinimumHeight(96);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(8, 6, 8, 6);
    column->setSpacing(5);
    buildHeader(column);

    m_tree = new SceneTree(this);
    m_tree->setProperty("testId", QStringLiteral("scene.tree"));
    auto* delegate = new SceneRowDelegate(m_tree);
    m_tree->setItemDelegate(delegate);
    column->addWidget(m_tree, 1);

    // (No listener on the tree's selection: every way the USER changes it passes through
    // SceneTree's handlers, which call onSelectionEdited once the event is done.)
    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* row, int column) {
        if (column == kNameColumn) {
            onRowRenamed(row);
        }
    });
    connect(m_tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* row) { onRowOpened(row, true); });
    connect(m_tree, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* row) { onRowOpened(row, false); });
    connect(m_tree, &QWidget::customContextMenuRequested, this, &ScenePanel::showRowMenu);
    // A change that came while a name was being typed is shown once the typing is over.
    connect(delegate, &QAbstractItemDelegate::closeEditor, this, [this]() {
        if (m_refreshQueued) {
            QTimer::singleShot(0, this, &ScenePanel::refresh);
        }
    });

    const int stored = PreferencesManager::instance().getValue(Constants::PREF_SCENE_PANEL_SORT, QStringLiteral("0")).toInt();
    m_sortMode = static_cast<Sort>(std::clamp(stored, 0, 2));
    m_sort->setCurrentIndex(static_cast<int>(m_sortMode));

    refresh();
}

void ScenePanel::buildHeader(QVBoxLayout* column) {
    auto* row = new QHBoxLayout();
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);

    auto* title = new QLabel(tr("Scene"), this);
    title->setObjectName(QStringLiteral("SceneTitle"));
    title->setProperty("testId", QStringLiteral("scene.selection")); // (its testValue: the rows selected)
    m_title = title;
    row->addWidget(title);
    row->addStretch(1);

    m_sort = new MenuPickerButton(this);
    m_sort->setObjectName(QStringLiteral("SceneSort"));
    m_sort->setProperty("testId", QStringLiteral("scene.sort"));
    m_sort->setCaptionPrefix(QStringLiteral(" "));
    m_sort->setItems({
        {tr("Manual Order"), false, tr("The rows in the order you gave them: drag a row to move it"), true},
        {tr("By Name"), false, tr("Each collection's rows by name"), true},
        {tr("By Kind"), false, tr("Each collection's rows by what they are — figures, objects, lights, cameras — then by name"), true},
    });
    m_sort->pickerMenu()->setToolTipsVisible(true);
    m_sort->setToolTip(tr("How the rows of each collection are listed"));
    connect(m_sort, &MenuPickerButton::currentChanged, this, &ScenePanel::setSortMode);
    row->addWidget(m_sort);

    m_addCollection = new QToolButton(this);
    m_addCollection->setObjectName(QStringLiteral("SceneNewCollection"));
    m_addCollection->setProperty("testId", QStringLiteral("scene.newcollection"));
    m_addCollection->setText(tr("New Collection"));
    m_addCollection->setToolTip(tr("Add a collection to organize the scene in, beside the others (drag a row onto it to move it in)"));
    connect(m_addCollection, &QToolButton::clicked, this, &ScenePanel::newCollection);
    row->addWidget(m_addCollection);

    column->addLayout(row);
}

// -- the rows ----------------------------------------------------------------------------------------

void ScenePanel::refresh() {
    if (!m_viewport || !m_tree) {
        return;
    }
    if (m_tree->editing()) {
        m_refreshQueued = true; // (the row under the editor must not go: shown when the typing ends)
        return;
    }
    m_refreshQueued = false;
    OutlineView view = m_viewport->outlineView();
    const bool  rows = !m_built || view.items != m_view.items; // (a drag in flight survives: its row is known by key)
    const bool  selection = rows || m_syncWanted || !(view.selection == m_view.selection);
    // The rows selected are kept across a rebuild where the list holds the same things (a
    // rename, a switch, a move): a light's and a camera's key is its index, which a delete or an
    // undo hands to another, so over any other change only the scene's own selection stays.
    bool sameThings = false;
    if (rows) {
        const auto keysOf = [](const OutlineView& v) {
            QSet<QString> keys;
            for (const OutlineItem& item : v.items) {
                keys.insert(itemKey(item));
            }
            return keys;
        };
        sameThings = keysOf(view) == keysOf(m_view);
    }
    m_view = std::move(view);
    if (rows) {
        rebuild(sameThings);
    }
    if (selection) {
        m_syncWanted = false;
        syncSelection();
    }
    publishTestValues();
}

void ScenePanel::rebuild(bool keepSelection) {
    m_building = true;
    const int scrolled = m_tree->verticalScrollBar() ? m_tree->verticalScrollBar()->value() : 0;
    QStringList selectedKeys;
    if (keepSelection) {
        for (QTreeWidgetItem* row : m_tree->selectedItems()) {
            selectedKeys.append(keyOf(row));
        }
    }
    m_tree->clear();

    // The collections (the tree's top level), what lies in each, and each figure's hair.
    std::map<int, std::vector<const OutlineItem*>> inCollection;
    std::map<int, std::vector<const OutlineItem*>> hairOf;
    std::vector<const OutlineItem*>                collections;
    for (const OutlineItem& item : m_view.items) {
        if (item.kind == OutlineKind::Collection) {
            collections.push_back(&item);
        } else if (item.kind == OutlineKind::Hair) {
            hairOf[item.parentModel].push_back(&item);
        } else {
            inCollection[item.collection].push_back(&item);
        }
    }
    // The collections in THEIR order whatever the sort (the first collection first: its order is
    // below every other's): the sort is of what is IN a collection.
    std::stable_sort(collections.begin(), collections.end(), [](const OutlineItem* a, const OutlineItem* b) {
        if ((a->id == kRootCollection) != (b->id == kRootCollection)) {
            return a->id == kRootCollection;
        }
        return a->order != b->order ? a->order < b->order : a->id < b->id;
    });

    const Sort sort = m_sortMode;
    auto before = [sort](const OutlineItem* a, const OutlineItem* b) {
        const auto byOrder = [](const OutlineItem* x, const OutlineItem* y) {
            if (x->order != y->order) {
                return x->order < y->order;
            }
            if (kindRank(x->kind) != kindRank(y->kind)) {
                return kindRank(x->kind) < kindRank(y->kind);
            }
            return x->id < y->id;
        };
        if (sort == Sort::Manual) {
            return byOrder(a, b);
        }
        if (sort == Sort::Kind && kindRank(a->kind) != kindRank(b->kind)) {
            return kindRank(a->kind) < kindRank(b->kind);
        }
        const int names = QString::fromStdString(a->name).compare(QString::fromStdString(b->name), Qt::CaseInsensitive);
        return names != 0 ? names < 0 : byOrder(a, b);
    };

    auto makeRow = [this](const OutlineItem& item) {
        auto* row = new QTreeWidgetItem();
        row->setText(kNameColumn, QString::fromStdString(item.name));
        row->setData(kNameColumn, RoleKind, static_cast<int>(item.kind));
        row->setData(kNameColumn, RoleId, item.id);
        row->setData(kNameColumn, RoleBone, -1);
        row->setData(kNameColumn, RoleHiddenViewport, item.hiddenViewport);
        row->setData(kNameColumn, RoleHiddenRender, item.hiddenRender);
        row->setData(kNameColumn, RoleDimViewport, item.dimmedViewport);
        row->setData(kNameColumn, RoleDimRender, item.dimmedRender);
        row->setData(kNameColumn, RoleUnselectable, item.unselectable);
        row->setData(kNameColumn, RoleDimSelect, item.dimmedSelect);
        row->setData(kNameColumn, RoleDetail, item.detail);
        row->setData(kNameColumn, RoleActive, item.active);
        row->setData(kNameColumn, RoleKey, itemKey(item));
        row->setData(kNameColumn, RoleSerial, static_cast<qulonglong>(item.serial));
        row->setData(kNameColumn, RoleOrder, item.order);
        row->setData(kNameColumn, RoleBonesBuilt, false);

        Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable;
        // ItemIsDragEnabled is the panel's own mark for "this row can be dragged" (the drag is
        // made by hand: SceneTree): every object but a hair, every collection but the first.
        if (item.kind == OutlineKind::Collection) {
            if (item.id != kRootCollection) {
                flags |= Qt::ItemIsDragEnabled; // (the first collection stays first)
            }
        } else if (item.kind != OutlineKind::Hair) {
            flags |= Qt::ItemIsDragEnabled;
        }
        row->setFlags(flags);

        row->setToolTip(kEyeColumn, item.hiddenViewport ? tr("Hidden in the viewport. Click to show it.")
                                    : item.dimmedViewport
                                          ? tr("Hidden in the viewport by its collection or its figure. Click to hide it itself as well.")
                                          : tr("Shown in the viewport. Click to hide it."));
        row->setToolTip(kSelectColumn,
                        item.unselectable
                            ? tr("Not selectable in the viewport: a click there passes over it. Click to make it selectable.")
                            : item.dimmedSelect
                                  ? tr("Not selectable in the viewport, by its collection or its figure. Click to make it "
                                       "unselectable itself as well.")
                                  : tr("Selectable in the viewport. Click to have clicks there pass over it."));
        if (item.kind != OutlineKind::Camera) {
            row->setToolTip(kRenderColumn, item.hiddenRender ? tr("Left out of renders. Click to include it.")
                                           : item.dimmedRender
                                                 ? tr("Left out of renders by its collection or its figure. Click to leave it out itself as well.")
                                                 : tr("Included in renders. Click to leave it out."));
        }
        return row;
    };

    std::vector<QTreeWidgetItem*> toOpen;
    std::vector<QTreeWidgetItem*> figuresToFill;
    std::function<void(QTreeWidgetItem*, const OutlineItem&)> fill = [&](QTreeWidgetItem* row, const OutlineItem& item) {
        const QString key = itemKey(item);
        if (item.kind == OutlineKind::Collection) {
            if (!m_known.contains(key)) { // a collection met for the first time starts open
                m_known.insert(key);
                m_open.insert(key);
            }
            std::vector<const OutlineItem*> children = inCollection[item.id];
            std::stable_sort(children.begin(), children.end(), before);
            for (const OutlineItem* child : children) {
                QTreeWidgetItem* childRow = makeRow(*child);
                row->addChild(childRow);
                fill(childRow, *child);
            }
        } else if (item.kind == OutlineKind::Figure) {
            for (const OutlineItem* hair : hairOf[item.id]) {
                row->addChild(makeRow(*hair));
            }
            if (item.detail > 0) {
                row->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator); // (her bones: made when she is opened)
                if (m_open.contains(key)) {
                    figuresToFill.push_back(row);
                }
            }
        } else {
            for (const OutlineItem* hair : hairOf[item.id]) { // (a hair listed under what it is fitted onto, whatever that is)
                row->addChild(makeRow(*hair));
            }
        }
        if (m_open.contains(key)) {
            toOpen.push_back(row);
        }
    };

    for (const OutlineItem* collection : collections) {
        QTreeWidgetItem* row = makeRow(*collection);
        m_tree->addTopLevelItem(row);
        fill(row, *collection);
    }
    for (QTreeWidgetItem* figure : figuresToFill) {
        buildBones(figure);
    }
    for (QTreeWidgetItem* row : toOpen) {
        row->setExpanded(true);
    }
    for (const QString& key : selectedKeys) {
        if (QTreeWidgetItem* row = rowByKey(key)) {
            row->setSelected(true);
        }
    }
    if (m_tree->verticalScrollBar()) {
        m_tree->verticalScrollBar()->setValue(scrolled);
    }
    m_built = true;
    m_building = false;
}

void ScenePanel::buildBones(QTreeWidgetItem* figureRow) {
    if (!figureRow || figureRow->data(kNameColumn, RoleBonesBuilt).toBool() || !m_viewport) {
        return;
    }
    const bool wasBuilding = m_building;
    m_building = true;
    const int                      model = idOf(figureRow);
    const qulonglong               serial = figureRow->data(kNameColumn, RoleSerial).toULongLong();
    const std::vector<OutlineBone> bones = m_viewport->outlineBones(model);
    std::vector<QTreeWidgetItem*>  rows(bones.size(), nullptr);
    for (std::size_t b = 0; b < bones.size(); ++b) {
        if (!bones[b].listed) {
            continue; // (the figure's own node: her row stands for it — what hangs from it is listed under her)
        }
        auto* row = new QTreeWidgetItem();
        row->setText(kNameColumn, QString::fromStdString(bones[b].name));
        row->setData(kNameColumn, RoleKind, static_cast<int>(OutlineKind::Bone));
        row->setData(kNameColumn, RoleId, model);
        row->setData(kNameColumn, RoleBone, static_cast<int>(b));
        row->setData(kNameColumn, RoleDimViewport, figureRow->data(kNameColumn, RoleHiddenViewport).toBool() ||
                                                       figureRow->data(kNameColumn, RoleDimViewport).toBool());
        row->setData(kNameColumn, RoleKey, QStringLiteral("b%1:%2").arg(serial).arg(b));
        row->setData(kNameColumn, RoleSerial, serial);
        row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        rows[b] = row;
    }
    // (A bone's parent may come after it in the list: every row is made first, then hung.)
    for (std::size_t b = 0; b < bones.size(); ++b) {
        if (rows[b] == nullptr) {
            continue;
        }
        const int        parent = bones[b].parent;
        QTreeWidgetItem* under = parent >= 0 && static_cast<std::size_t>(parent) < rows.size() &&
                                         static_cast<std::size_t>(parent) != b
                                     ? rows[static_cast<std::size_t>(parent)]
                                     : nullptr;
        (under != nullptr ? under : figureRow)->addChild(rows[b]);
    }
    for (QTreeWidgetItem* row : rows) {
        if (row != nullptr && m_open.contains(keyOf(row))) {
            row->setExpanded(true);
        }
    }
    figureRow->setData(kNameColumn, RoleBonesBuilt, true);
    m_building = wasBuilding;
}

// -- the selection, both ways ------------------------------------------------------------------------

QList<QTreeWidgetItem*> ScenePanel::selectedRows() const {
    // As listed, top to bottom (the view's own list is in the order the rows were selected).
    QList<QTreeWidgetItem*>               rows;
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* under) {
        for (int c = 0; c < under->childCount(); ++c) {
            QTreeWidgetItem* child = under->child(c);
            if (child->isSelected()) {
                rows.append(child);
            }
            walk(child);
        }
    };
    if (!m_tree->selectedItems().isEmpty()) {
        walk(m_tree->invisibleRootItem());
    }
    return rows;
}

QTreeWidgetItem* ScenePanel::primaryRow() const {
    QTreeWidgetItem* current = m_tree->currentItem();
    if (current && current->isSelected()) {
        return current;
    }
    const QList<QTreeWidgetItem*> rows = selectedRows();
    return rows.isEmpty() ? nullptr : rows.first();
}

QString ScenePanel::selectionSignature() const {
    QTreeWidgetItem* primary = primaryRow();
    QString          signature = primary ? keyOf(primary) : QString();
    for (QTreeWidgetItem* row : selectedRows()) {
        signature += QLatin1Char('|') + keyOf(row);
    }
    return signature;
}

void ScenePanel::setCurrentRow(QTreeWidgetItem* row) {
    // (Never QTreeWidget::setCurrentItem: in a view of several selected rows it selects the row
    // ALONE — the current row is moved, and the selection left to who moves it.)
    m_tree->selectionModel()->setCurrentIndex(row ? m_tree->indexOfRow(row) : QModelIndex(), QItemSelectionModel::NoUpdate);
}

void ScenePanel::selectAlone(QTreeWidgetItem* row) {
    m_tree->clearSelection();
    if (row) {
        row->setSelected(true);
    }
    setCurrentRow(row);
}

void ScenePanel::pressSelect(QTreeWidgetItem* row, bool left, Qt::KeyboardModifiers held) {
    m_releaseAlone.clear();
    const bool shift = held.testFlag(Qt::ShiftModifier);
    const bool ctrl = held.testFlag(Qt::ControlModifier);
    if (!row) {
        if (left && !shift && !ctrl) { // (a click on nothing: nothing selected)
            selectAlone(nullptr);
            m_anchor.clear();
        }
        return;
    }
    if (!left) {
        // Another button (the menu's): a row that is not selected is selected alone; one that is
        // keeps the others — the menu is theirs together.
        if (!row->isSelected()) {
            selectAlone(row);
            m_anchor = keyOf(row);
        } else {
            setCurrentRow(row);
        }
        return;
    }
    if (shift) {
        // The run of rows showing from the anchor to this one (Ctrl: added to what is selected).
        QList<QTreeWidgetItem*>               showing;
        std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* under) {
            for (int c = 0; c < under->childCount(); ++c) {
                QTreeWidgetItem* child = under->child(c);
                showing.append(child);
                if (child->isExpanded()) {
                    walk(child);
                }
            }
        };
        walk(m_tree->invisibleRootItem());
        const int to = static_cast<int>(showing.indexOf(row));
        int       from = static_cast<int>(showing.indexOf(rowByKey(m_anchor)));
        if (from < 0) {
            from = to; // (no anchor, or one that is not showing: the row alone, which becomes it)
            m_anchor = keyOf(row);
        }
        if (!ctrl) {
            m_tree->clearSelection();
        }
        for (int at = std::min(from, to); at >= 0 && at <= std::max(from, to); ++at) {
            showing.at(at)->setSelected(true);
        }
        setCurrentRow(row);
        return;
    }
    if (ctrl) {
        row->setSelected(!row->isSelected());
        setCurrentRow(row);
        m_anchor = keyOf(row);
        return;
    }
    if (row->isSelected() && m_tree->selectedItems().size() > 1) {
        // One of several selected rows: they stay (the press may become their drag), and the row
        // is selected alone at the release if it does not.
        m_releaseAlone = keyOf(row);
        setCurrentRow(row);
        return;
    }
    selectAlone(row);
    m_anchor = keyOf(row);
}

void ScenePanel::releaseSelect(QTreeWidgetItem* row) {
    const QString pending = m_releaseAlone;
    m_releaseAlone.clear();
    if (pending.isEmpty() || !row || keyOf(row) != pending) {
        return;
    }
    selectAlone(row);
    m_anchor = pending;
    onSelectionEdited(true);
}

void ScenePanel::onSelectionEdited(bool force) {
    if (m_building || !m_viewport) {
        return;
    }
    const QString signature = selectionSignature();
    if (!force && signature == m_selectionSignature) {
        publishTestValues();
        return;
    }
    m_selectionSignature = signature;
    // THE SCENE'S SELECTION FOLLOWS THE PRIMARY ROW; the other selected rows are the panel's own —
    // but for the bone rows of the primary's figure, which are her other selected joints.
    QTreeWidgetItem* primary = primaryRow();
    if (!primary) {
        m_currentCollection = -1;
        m_viewport->clearOutlineSelection();
    } else if (isCollection(primary)) {
        // A collection selects nothing in the scene: it is the panel's own current row.
        m_currentCollection = idOf(primary);
        m_selectionAtCollection = m_view.selection;
    } else if (kindOf(primary) == OutlineKind::Bone) {
        m_currentCollection = -1;
        std::vector<int> others;
        for (QTreeWidgetItem* row : selectedRows()) {
            if (row != primary && kindOf(row) == OutlineKind::Bone && idOf(row) == idOf(primary)) {
                others.push_back(boneOf(row));
            }
        }
        m_viewport->selectOutlineBones(idOf(primary), boneOf(primary), others);
    } else {
        m_currentCollection = -1;
        m_viewport->selectOutlineItem(kindOf(primary), idOf(primary), -1);
    }
    // What was really selected — a bone of the face selects the head — shown at once, with the
    // rows the user selected beside it kept.
    m_ownEdit = true;
    m_syncWanted = true;
    refresh();
    m_ownEdit = false;
}

void ScenePanel::dropHiddenSelection() {
    // A row inside a closed row is not one the user sees selected: it is let go (the scene's own
    // selection stays the scene's: its row is selected again, shown or not).
    bool dropped = false;
    for (QTreeWidgetItem* row : m_tree->selectedItems()) {
        for (QTreeWidgetItem* above = row->parent(); above; above = above->parent()) {
            if (!above->isExpanded()) {
                row->setSelected(false);
                dropped = true;
                break;
            }
        }
    }
    if (dropped) {
        m_ownEdit = true;
        syncSelection(false);
        m_ownEdit = false;
    }
}

void ScenePanel::syncSelection(bool revealJoints) {
    const OutlineSelection& selection = m_view.selection;
    // The rows the user selected beside the scene's are kept while the scene's selection is what
    // the panel last showed (its own edit, a rebuild of the same rows); a selection made anywhere
    // else replaces them.
    const bool keep = m_ownEdit || selection == m_syncedSelection;
    // A collection the user made current stays current until the scene's selection moves on.
    if (m_currentCollection >= 0 && !(selection == m_selectionAtCollection)) {
        m_currentCollection = -1;
    }

    QTreeWidgetItem* wanted = nullptr;
    bool             reveal = false;
    std::function<QTreeWidgetItem*(QTreeWidgetItem*, const std::function<bool(QTreeWidgetItem*)>&)> find =
        [&find](QTreeWidgetItem* under, const std::function<bool(QTreeWidgetItem*)>& is) -> QTreeWidgetItem* {
        for (int c = 0; c < under->childCount(); ++c) {
            QTreeWidgetItem* child = under->child(c);
            if (is(child)) {
                return child;
            }
            if (QTreeWidgetItem* found = find(child, is)) {
                return found;
            }
        }
        return nullptr;
    };
    QTreeWidgetItem*        top = m_tree->invisibleRootItem();
    QList<QTreeWidgetItem*> joints; // the rows of the scene's selected joints (bone rows mirror exactly these)
    if (m_currentCollection >= 0) {
        const int id = m_currentCollection;
        wanted = find(top, [id](QTreeWidgetItem* row) { return isCollection(row) && idOf(row) == id; });
        if (!wanted) {
            m_currentCollection = -1;
        }
    }
    if (selection.valid && selection.kind == OutlineKind::Bone) {
        // Her selected joints' rows — where her bones are showing (she is open).
        const int        id = selection.id;
        QTreeWidgetItem* model = find(top, [id](QTreeWidgetItem* row) {
            return outlineKindIsModel(kindOf(row)) && idOf(row) == id;
        });
        if (model && model->data(kNameColumn, RoleBonesBuilt).toBool() && model->isExpanded()) {
            QHash<int, QTreeWidgetItem*>          byBone;
            std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* under) {
                for (int c = 0; c < under->childCount(); ++c) {
                    QTreeWidgetItem* child = under->child(c);
                    if (kindOf(child) == OutlineKind::Bone) {
                        byBone.insert(boneOf(child), child);
                        walk(child);
                    }
                }
            };
            walk(model);
            if (QTreeWidgetItem* row = byBone.value(selection.bone, nullptr)) {
                joints.append(row);
            }
            for (const int bone : selection.group) {
                if (QTreeWidgetItem* row = byBone.value(bone, nullptr)) {
                    joints.append(row);
                }
            }
        }
    }
    if (!wanted && selection.valid) {
        const int id = selection.id;
        if (selection.kind == OutlineKind::Light || selection.kind == OutlineKind::Camera) {
            const OutlineKind kind = selection.kind;
            wanted = find(top, [kind, id](QTreeWidgetItem* row) { return kindOf(row) == kind && idOf(row) == id; });
        } else if (selection.kind != OutlineKind::Collection) {
            QTreeWidgetItem* model = find(top, [id](QTreeWidgetItem* row) {
                return outlineKindIsModel(kindOf(row)) && idOf(row) == id;
            });
            wanted = model;
            if (!joints.isEmpty() && kindOf(joints.first()) == OutlineKind::Bone && boneOf(joints.first()) == selection.bone) {
                wanted = joints.first();
                reveal = revealJoints;
            }
        }
    }

    m_building = true;
    if (reveal) { // (the rows above her joints opened, and remembered as open)
        for (QTreeWidgetItem* joint : joints) {
            for (QTreeWidgetItem* above = joint->parent(); above; above = above->parent()) {
                if (!above->isExpanded()) {
                    above->setExpanded(true);
                    m_open.insert(keyOf(above));
                }
            }
        }
    }
    // The rows selected: the scene's own, and — kept — the user's others; a bone's row only ever
    // as one of the scene's joints.
    QSet<QTreeWidgetItem*> rows;
    if (keep) {
        for (QTreeWidgetItem* row : m_tree->selectedItems()) {
            if (kindOf(row) != OutlineKind::Bone) {
                rows.insert(row);
            }
        }
    }
    if (wanted) {
        rows.insert(wanted);
    }
    for (QTreeWidgetItem* joint : joints) {
        rows.insert(joint);
    }
    for (QTreeWidgetItem* row : m_tree->selectedItems()) {
        if (!rows.contains(row)) {
            row->setSelected(false);
        }
    }
    for (QTreeWidgetItem* row : rows) {
        if (!row->isSelected()) {
            row->setSelected(true);
        }
    }
    if (wanted) {
        if (m_tree->currentItem() != wanted) {
            setCurrentRow(wanted);
            bool showing = true;
            for (QTreeWidgetItem* above = wanted->parent(); above; above = above->parent()) {
                showing = showing && above->isExpanded();
            }
            if (showing) {
                m_tree->scrollToItem(wanted);
            }
        }
    } else if (rows.isEmpty()) {
        setCurrentRow(nullptr);
    }
    m_building = false;
    if (!keep) {
        m_anchor = wanted ? keyOf(wanted) : QString(); // (a Shift + click runs from what the scene selected)
    }
    m_syncedSelection = selection;
    m_selectionSignature = selectionSignature();
}

// -- the edits ---------------------------------------------------------------------------------------

void ScenePanel::onRowRenamed(QTreeWidgetItem* row) {
    if (m_building || !row || !m_viewport) {
        return;
    }
    const OutlineKind kind = kindOf(row);
    if (kind == OutlineKind::Bone) {
        return;
    }
    m_viewport->renameOutlineItem(kind, idOf(row), row->text(kNameColumn).trimmed());
    // The name as the scene took it (made its own, or refused) is shown once the editor is gone.
    m_built = false;
    m_refreshQueued = true;
    QTimer::singleShot(0, this, &ScenePanel::refresh);
}

void ScenePanel::onRowOpened(QTreeWidgetItem* row, bool open) {
    if (m_building || !row) {
        return;
    }
    const QString key = keyOf(row);
    if (open) {
        m_open.insert(key);
        if (kindOf(row) == OutlineKind::Figure) {
            buildBones(row);
            // Her selected joint, if she has one, is shown among the rows just made.
            if (m_view.selection.valid && m_view.selection.kind == OutlineKind::Bone &&
                m_view.selection.id == idOf(row) && m_currentCollection < 0) {
                m_ownEdit = true; // (the rows selected beside her joint stay)
                syncSelection();
                m_ownEdit = false;
            }
        }
    } else {
        m_open.remove(key);
        dropHiddenSelection();
    }
    publishTestValues();
}

void ScenePanel::openSubtree(QTreeWidgetItem* row, bool open) {
    if (!row) {
        return;
    }
    if (open) {
        if (kindOf(row) == OutlineKind::Figure) {
            buildBones(row); // (her bones are made when her row is first opened)
        }
        if (row->childCount() > 0) {
            row->setExpanded(true);
            m_open.insert(keyOf(row));
        }
        for (int c = 0; c < row->childCount(); ++c) {
            openSubtree(row->child(c), true);
        }
    } else {
        for (int c = 0; c < row->childCount(); ++c) {
            openSubtree(row->child(c), false);
        }
        if (row->isExpanded()) {
            row->setExpanded(false);
        }
        m_open.remove(keyOf(row));
    }
}

void ScenePanel::setOpenUnder(const QList<QTreeWidgetItem*>& rows, bool open) {
    // The rows named and EVERYTHING under them, and nothing else: what is open or closed beside
    // them stays as it is. (No rows named: the whole list.)
    m_building = true;
    m_tree->setUpdatesEnabled(false);
    if (rows.isEmpty()) {
        for (int t = 0; t < m_tree->topLevelItemCount(); ++t) {
            openSubtree(m_tree->topLevelItem(t), open);
        }
    } else {
        for (QTreeWidgetItem* row : rows) {
            openSubtree(row, open);
        }
    }
    m_tree->setUpdatesEnabled(true);
    m_building = false;
    if (open) {
        // Her selected joints, if she has any, are shown among the rows just made.
        m_ownEdit = true;
        syncSelection();
        m_ownEdit = false;
    } else {
        dropHiddenSelection();
    }
    publishTestValues();
}

void ScenePanel::toggleSwitch(QTreeWidgetItem* row, OutlineSwitch which) {
    const bool forRender = which == OutlineSwitch::Render;
    if (!row || !m_viewport || !hasSwitches(row) || (forRender && !hasRenderSwitch(row))) {
        return;
    }
    const bool hidden = row->data(kNameColumn, forRender ? RoleHiddenRender
                                               : which == OutlineSwitch::Select ? RoleUnselectable : RoleHiddenViewport)
                            .toBool();
    // A selected row's switch is every selected row's: all of them made what THIS row becomes,
    // one undo step. A row that is not selected: its own alone.
    std::vector<OutlineRef> rows;
    if (row->isSelected()) {
        for (QTreeWidgetItem* selected : selectedRows()) {
            if (hasSwitches(selected) && (!forRender || hasRenderSwitch(selected))) {
                rows.push_back(OutlineRef{kindOf(selected), idOf(selected)});
            }
        }
    } else {
        rows.push_back(OutlineRef{kindOf(row), idOf(row)});
    }
    m_viewport->setOutlineSwitchOf(rows, which, !hidden);
    refresh();
}

QTreeWidgetItem* ScenePanel::rowByKey(const QString& key) const {
    if (key.isEmpty()) {
        return nullptr;
    }
    std::function<QTreeWidgetItem*(QTreeWidgetItem*)> find = [&](QTreeWidgetItem* under) -> QTreeWidgetItem* {
        for (int c = 0; c < under->childCount(); ++c) {
            QTreeWidgetItem* child = under->child(c);
            if (keyOf(child) == key) {
                return child;
            }
            if (!key.startsWith(QLatin1Char('b')) && kindOf(child) != OutlineKind::Collection) {
                continue; // (only a bone's key is looked for below an object)
            }
            if (QTreeWidgetItem* found = find(child)) {
                return found;
            }
        }
        return nullptr;
    };
    return find(m_tree->invisibleRootItem());
}

bool ScenePanel::manualOrder() const { return m_sortMode == Sort::Manual; }

QList<QTreeWidgetItem*> ScenePanel::dragRowsFor(const QString& key) const {
    QTreeWidgetItem* pressed = rowByKey(key);
    if (!pressed || !(pressed->flags() & Qt::ItemIsDragEnabled)) {
        return {};
    }
    // The pressed row, and with it every selected row of its kind that can be moved (objects, or
    // collections), as listed.
    QList<QTreeWidgetItem*> rows;
    if (pressed->isSelected()) {
        const bool collections = isCollection(pressed);
        for (QTreeWidgetItem* row : selectedRows()) {
            if ((row->flags() & Qt::ItemIsDragEnabled) && isCollection(row) == collections) {
                rows.append(row);
            }
        }
    }
    if (!rows.contains(pressed)) {
        rows = {pressed};
    }
    return rows;
}

void ScenePanel::dropRow(QTreeWidgetItem* row, QTreeWidgetItem* target, int where) {
    if (row) {
        dropRows({row}, row, target, where);
    }
}

void ScenePanel::dropRows(const QList<QTreeWidgetItem*>& rows, QTreeWidgetItem* pressed, QTreeWidgetItem* target, int where) {
    if (rows.isEmpty() || !target || rows.contains(target)) {
        return;
    }
    for (QTreeWidgetItem* row : rows) {
        if (!(row->flags() & Qt::ItemIsDragEnabled) || isCollection(row) != isCollection(rows.first())) {
            return;
        }
    }
    // (A row taken out and put back is no longer selected: the moved rows are found again by key.)
    QStringList keys;
    for (QTreeWidgetItem* row : rows) {
        keys.append(keyOf(row));
    }
    const QString pressedKey = pressed && rows.contains(pressed) ? keyOf(pressed) : keys.first();
    if (isCollection(rows.first())) {
        // Among the collections: before or after @p target (never before the first), the others
        // after the first of them, in their order.
        if (!isCollection(target) || where == 0) {
            return;
        }
        m_building = true;
        for (qsizetype r = 0; r < rows.size(); ++r) {
            QTreeWidgetItem* row = rows.at(r);
            const bool       open = row->isExpanded();
            m_tree->takeTopLevelItem(m_tree->indexOfTopLevelItem(row));
            int index = r == 0 ? m_tree->indexOfTopLevelItem(target) + (where > 0 ? 1 : 0)
                               : m_tree->indexOfTopLevelItem(rows.at(r - 1)) + 1;
            index = std::clamp(index, m_tree->topLevelItemCount() > 0 ? 1 : 0, m_tree->topLevelItemCount());
            m_tree->insertTopLevelItem(index, row);
            row->setExpanded(open);
        }
        m_building = false;
        if (QTreeWidgetItem* current = rowByKey(pressedKey)) {
            m_currentCollection = idOf(current); // (the moved collection is the current row)
            m_selectionAtCollection = m_view.selection;
        }
    } else {
        for (qsizetype r = 0; r < rows.size(); ++r) {
            QTreeWidgetItem* row = rows.at(r);
            if (r > 0) { // (after the row before it, wherever that went)
                QTreeWidgetItem* before = rows.at(r - 1);
                moveRow(row, before->parent(), before->parent() ? before->parent()->indexOfChild(before) + 1 : 0);
            } else if (where == 0) {
                moveRow(row, target, target->childCount());
            } else {
                QTreeWidgetItem* collection = target->parent();
                if (!isCollection(collection)) {
                    return;
                }
                moveRow(row, collection, collection->indexOfChild(target) + (where > 0 ? 1 : 0));
            }
        }
    }
    m_building = true;
    m_tree->clearSelection();
    for (const QString& key : keys) {
        if (QTreeWidgetItem* row = rowByKey(key)) {
            row->setSelected(true);
        }
    }
    setCurrentRow(rowByKey(pressedKey));
    m_building = false;
    commitArrangement();
}

void ScenePanel::moveRow(QTreeWidgetItem* row, QTreeWidgetItem* into, int index) {
    if (!row || !into || !isCollection(into) || !isPlaced(row) || isCollection(row) || !row->parent()) {
        return;
    }
    m_building = true;
    QTreeWidgetItem* from = row->parent();
    const int        was = from->indexOfChild(row);
    const bool       open = row->isExpanded();
    if (from == into && was < index) {
        --index; // (taking it out moves what follows up by one)
    }
    from->takeChild(was);
    into->insertChild(std::clamp(index, 0, into->childCount()), row);
    row->setExpanded(open);
    into->setExpanded(true);
    m_open.insert(keyOf(into));
    m_building = false;
}

void ScenePanel::commitArrangement() {
    if (!m_viewport) {
        return;
    }
    // Where each row was (by key), to tell what the drop changed.
    QHash<QString, const OutlineItem*> was;
    for (const OutlineItem& item : m_view.items) {
        was.insert(itemKey(item), &item);
    }
    std::vector<OutlinePlacement> placements;
    QHash<int, int>               lastOrder; // (sorted lists: the next free place at a collection's end)
    for (const OutlineItem& item : m_view.items) {
        if (item.kind != OutlineKind::Hair && item.kind != OutlineKind::Collection) {
            lastOrder[item.collection] = std::max(lastOrder.value(item.collection, -1), item.order);
        }
    }
    for (int t = 0; t < m_tree->topLevelItemCount(); ++t) {
        QTreeWidgetItem* collection = m_tree->topLevelItem(t);
        if (!isCollection(collection)) {
            continue;
        }
        const int id = idOf(collection);
        // The collections' order is the rows' order, whatever the sort (the sort is of what is in them).
        placements.push_back({OutlineKind::Collection, id, -1, t});
        int place = 0;
        for (int c = 0; c < collection->childCount(); ++c) {
            QTreeWidgetItem* row = collection->child(c);
            if (!isPlaced(row)) {
                continue;
            }
            const OutlineItem* before = was.value(keyOf(row), nullptr);
            if (m_sortMode == Sort::Manual) {
                // The user's order IS the rows' order: every row of the collection says its place.
                placements.push_back({kindOf(row), idOf(row), id, place});
            } else if (before && before->collection != id) {
                // A sorted list keeps its order; a row moved INTO a collection goes last there.
                const int next = lastOrder.value(id, -1) + 1;
                lastOrder[id] = next;
                placements.push_back({kindOf(row), idOf(row), id, next});
            }
            ++place;
        }
    }
    if (!placements.empty()) {
        m_viewport->arrangeOutline(placements);
    }
    m_built = false; // (the rows as the SCENE has them, whatever it made of the request)
    refresh();
}

void ScenePanel::newCollection() {
    if (!m_viewport) {
        return;
    }
    // Beside the others, after the last: collections are flat, none is made inside another.
    const int id = m_viewport->addOutlineCollection();
    if (id < 0) {
        return;
    }
    m_currentCollection = id;
    m_selectionAtCollection = m_viewport->outlineView().selection;
    m_built = false;
    refresh();
    if (QTreeWidgetItem* row = rowByKey(QStringLiteral("c%1").arg(id))) {
        m_tree->scrollToItem(row);
    }
}

void ScenePanel::renameCurrent(const QString& name) {
    QTreeWidgetItem* row = primaryRow();
    if (!row || !m_viewport || kindOf(row) == OutlineKind::Bone) {
        return;
    }
    m_viewport->renameOutlineItem(kindOf(row), idOf(row), name.trimmed());
    m_built = false;
    refresh();
}

void ScenePanel::beginRename() {
    QTreeWidgetItem* row = primaryRow();
    if (row && (row->flags() & Qt::ItemIsEditable)) {
        m_tree->editItem(row, kNameColumn);
    }
}

void ScenePanel::deleteCurrent() {
    if (!m_viewport) {
        return;
    }
    // Every selected row (a joint is no object, and the first collection is always there).
    std::vector<OutlineRef> rows;
    bool                    collection = false;
    for (QTreeWidgetItem* row : selectedRows()) {
        const OutlineKind kind = kindOf(row);
        if (kind == OutlineKind::Bone || isFirstCollection(row)) {
            continue;
        }
        collection = collection || kind == OutlineKind::Collection;
        rows.push_back(OutlineRef{kind, idOf(row)});
    }
    if (rows.empty()) {
        return;
    }
    if (collection) {
        // What was in a collection goes to the first one, which becomes the current row.
        m_currentCollection = kRootCollection;
        m_selectionAtCollection = m_view.selection;
    }
    m_viewport->deleteOutlineItems(rows);
    m_built = false;
    refresh();
}

void ScenePanel::lookThroughCurrent() {
    QTreeWidgetItem* row = primaryRow();
    if (row && m_viewport && kindOf(row) == OutlineKind::Camera) {
        m_viewport->lookThroughCamera(idOf(row));
        refresh();
    }
}

void ScenePanel::setSortMode(int mode) {
    const Sort wanted = static_cast<Sort>(std::clamp(mode, 0, 2));
    if (m_sort->currentIndex() != static_cast<int>(wanted)) {
        m_sort->setCurrentIndex(static_cast<int>(wanted));
    }
    if (wanted == m_sortMode) {
        return;
    }
    m_sortMode = wanted;
    PreferencesManager::instance().setValue(Constants::PREF_SCENE_PANEL_SORT, QString::number(static_cast<int>(wanted)));
    m_built = false;
    refresh();
}

// -- the menu ----------------------------------------------------------------------------------------

void ScenePanel::showRowMenu(const QPoint& at) {
    // The menu is the row's under the pointer — and, where that row is one of several selected,
    // theirs together. (The press that asked for it selected the row if it was not: SceneTree's
    // mousePressEvent; a menu asked for by the keyboard comes here with the row as it is.)
    QTreeWidgetItem* row = m_tree->itemAt(at);
    if (row && !row->isSelected()) {
        selectAlone(row);
        m_anchor = keyOf(row);
        onSelectionEdited(true);
        row = m_tree->itemAt(at);
    }
    const QString key = row ? keyOf(row) : QString(); // (the row is found again by key when an entry is chosen)
    const bool    several = row && selectedRows().size() > 1;
    QMenu         menu(this);
    if (row) {
        const OutlineKind kind = kindOf(row);
        if (kind == OutlineKind::Camera) {
            QAction* look = menu.addAction(tr("Look Through"));
            look->setEnabled(!row->data(kNameColumn, RoleActive).toBool());
            connect(look, &QAction::triggered, this, &ScenePanel::lookThroughCurrent);
            menu.addSeparator();
        }
        if (row->flags() & Qt::ItemIsEditable) {
            connect(menu.addAction(tr("Rename")), &QAction::triggered, this, &ScenePanel::beginRename);
        }
        if (hasSwitches(row)) {
            const bool hiddenViewport = row->data(kNameColumn, RoleHiddenViewport).toBool();
            connect(menu.addAction(hiddenViewport ? tr("Show in Viewport") : tr("Hide in Viewport")), &QAction::triggered,
                    this, [this, key]() { toggleSwitch(rowByKey(key), OutlineSwitch::Viewport); });
            const bool unselectable = row->data(kNameColumn, RoleUnselectable).toBool();
            connect(menu.addAction(unselectable ? tr("Make Selectable in Viewport") : tr("Make Unselectable in Viewport")),
                    &QAction::triggered, this, [this, key]() { toggleSwitch(rowByKey(key), OutlineSwitch::Select); });
        }
        if (hasRenderSwitch(row)) {
            const bool hiddenRender = row->data(kNameColumn, RoleHiddenRender).toBool();
            connect(menu.addAction(hiddenRender ? tr("Include in Renders") : tr("Leave Out of Renders")),
                    &QAction::triggered, this, [this, key]() { toggleSwitch(rowByKey(key), OutlineSwitch::Render); });
        }
        menu.addSeparator();
    }
    connect(menu.addAction(tr("New Collection")), &QAction::triggered, this, &ScenePanel::newCollection);
    if (row) {
        // (Every selected row: enabled where one of them can be deleted.)
        bool deletable = false;
        for (QTreeWidgetItem* selected : selectedRows()) {
            deletable = deletable || (kindOf(selected) != OutlineKind::Bone && !isFirstCollection(selected));
        }
        if (several || kindOf(row) != OutlineKind::Bone) {
            QAction* remove = menu.addAction(!several && isCollection(row) ? tr("Delete Collection") : tr("Delete"));
            remove->setEnabled(deletable);
            connect(remove, &QAction::triggered, this, &ScenePanel::deleteCurrent);
        }
    }
    menu.addSeparator();
    // Under the row asked on (the selected rows, where it is one of several) and nowhere else; on
    // no row: the whole list.
    const auto openUnder = [this, key](bool open) {
        QTreeWidgetItem*        asked = rowByKey(key);
        QList<QTreeWidgetItem*> rows;
        if (asked) {
            rows = selectedRows();
            if (!rows.contains(asked) || rows.size() < 2) {
                rows = {asked};
            }
        } else if (!key.isEmpty()) {
            return; // (the row went while the menu was open)
        }
        setOpenUnder(rows, open);
    };
    connect(menu.addAction(tr("Expand All")), &QAction::triggered, this, [openUnder]() { openUnder(true); });
    connect(menu.addAction(tr("Collapse All")), &QAction::triggered, this, [openUnder]() { openUnder(false); });
    menu.exec(m_tree->viewport()->mapToGlobal(at));
}

// -- the tests' door ---------------------------------------------------------------------------------

QTreeWidgetItem* ScenePanel::rowAt(int row) const {
    int                                               at = 0;
    std::function<QTreeWidgetItem*(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* under) -> QTreeWidgetItem* {
        for (int c = 0; c < under->childCount(); ++c) {
            QTreeWidgetItem* child = under->child(c);
            if (at++ == row) {
                return child;
            }
            if (child->isExpanded()) {
                if (QTreeWidgetItem* found = walk(child)) {
                    return found;
                }
            }
        }
        return nullptr;
    };
    return row < 0 ? nullptr : walk(m_tree->invisibleRootItem());
}

void ScenePanel::publishTestValues() {
    // The tree: how many rows are showing. The panel: the place among them of the PRIMARY row —
    // the one the scene's selection follows (-1: none). The title: how many rows are selected.
    int                                   showing = 0;
    int                                   current = -1;
    QTreeWidgetItem*                      currentRow = primaryRow();
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* under) {
        for (int c = 0; c < under->childCount(); ++c) {
            QTreeWidgetItem* child = under->child(c);
            if (child == currentRow) {
                current = showing;
            }
            ++showing;
            if (child->isExpanded()) {
                walk(child);
            }
        }
    };
    walk(m_tree->invisibleRootItem());
    m_tree->setProperty("testValue", showing);
    setProperty("testValue", current);
    if (m_title) {
        m_title->setProperty("testValue", static_cast<int>(m_tree->selectedItems().size()));
    }
}

void ScenePanel::pressRow(int row, Qt::MouseButton button, Qt::KeyboardModifiers held) {
    // A REAL click, as a mouse makes one: a press on the row's name and a release, each a mouse
    // event sent to the tree's viewport, through its own handlers.
    QTreeWidgetItem* at = rowAt(row);
    if (!at) {
        return;
    }
    m_tree->scrollToItem(at);
    QWidget*     port = m_tree->viewport();
    const QRect  name = m_tree->visualRect(m_tree->indexOfRow(at));
    const QPoint point(std::clamp(name.left() + 30, name.left() + 1, std::max(name.left() + 1, name.right() - 1)),
                       name.center().y());
    const auto   send = [port, held](QEvent::Type type, const QPoint& where, Qt::MouseButton pressed, Qt::MouseButtons down) {
        QMouseEvent event(type, QPointF(where), QPointF(port->mapToGlobal(where)), pressed, down, held);
        QApplication::sendEvent(port, &event);
    };
    send(QEvent::MouseButtonPress, point, button, button);
    send(QEvent::MouseButtonRelease, point, button, Qt::NoButton);
    publishTestValues();
}

void ScenePanel::clickRow(int row) { pressRow(row, Qt::LeftButton, Qt::NoModifier); }

void ScenePanel::ctrlClickRow(int row) { pressRow(row, Qt::LeftButton, Qt::ControlModifier); }

void ScenePanel::shiftClickRow(int row) { pressRow(row, Qt::LeftButton, Qt::ShiftModifier); }

void ScenePanel::ctrlShiftClickRow(int row) { pressRow(row, Qt::LeftButton, Qt::ControlModifier | Qt::ShiftModifier); }

void ScenePanel::rightPressRow(int row) { pressRow(row, Qt::RightButton, Qt::NoModifier); }

void ScenePanel::expandAllUnder(int row) {
    QTreeWidgetItem* at = rowAt(row);
    if (at || row < 0) {
        setOpenUnder(at ? QList<QTreeWidgetItem*>{at} : QList<QTreeWidgetItem*>{}, true);
    }
}

void ScenePanel::collapseAllUnder(int row) {
    QTreeWidgetItem* at = rowAt(row);
    if (at || row < 0) {
        setOpenUnder(at ? QList<QTreeWidgetItem*>{at} : QList<QTreeWidgetItem*>{}, false);
    }
}

void ScenePanel::toggleViewportRow(int row) { toggleSwitch(rowAt(row), OutlineSwitch::Viewport); }

void ScenePanel::toggleRenderRow(int row) { toggleSwitch(rowAt(row), OutlineSwitch::Render); }

void ScenePanel::toggleSelectRow(int row) { toggleSwitch(rowAt(row), OutlineSwitch::Select); }

void ScenePanel::expandRow(int row) {
    if (QTreeWidgetItem* at = rowAt(row)) {
        at->setExpanded(true);
        publishTestValues();
    }
}

void ScenePanel::collapseRow(int row) {
    if (QTreeWidgetItem* at = rowAt(row)) {
        at->setExpanded(false);
        publishTestValues();
    }
}

void ScenePanel::dragRows(int fromAndTo, int part) {
    // A REAL drag, as a mouse makes one: a press on the first row's name, moves to the second
    // row, a release - each a mouse event sent to the tree's viewport, through its own handlers.
    QTreeWidgetItem* from = rowAt(fromAndTo / 1000);
    QTreeWidgetItem* to = rowAt(fromAndTo % 1000);
    if (!from || !to) {
        return;
    }
    const QString toKey = keyOf(to);
    m_tree->scrollToItem(from);
    QWidget*     port = m_tree->viewport();
    const QRect  first = m_tree->visualRect(m_tree->indexOfRow(from));
    const QPoint start(first.left() + 30, first.center().y());
    const auto   send = [port](QEvent::Type type, const QPoint& at, Qt::MouseButton button, Qt::MouseButtons held) {
        QMouseEvent event(type, QPointF(at), QPointF(port->mapToGlobal(at)), button, held, Qt::NoModifier);
        QApplication::sendEvent(port, &event);
    };
    send(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    // (The press selected the row, which may have rebuilt the rows: the target is found again.)
    to = rowByKey(toKey);
    if (!to) {
        send(QEvent::MouseButtonRelease, start, Qt::LeftButton, Qt::NoButton);
        return;
    }
    m_tree->scrollToItem(to);
    const QRect second = m_tree->visualRect(m_tree->indexOfRow(to));
    const int   y = part < 0 ? second.top() + 2 : (part > 0 ? second.bottom() - 2 : second.center().y());
    const QPoint end(second.left() + 30, y);
    const QPoint from0 = start + QPoint(0, 3);
    send(QEvent::MouseMove, from0, Qt::NoButton, Qt::LeftButton);
    for (int step = 1; step <= 6; ++step) {
        send(QEvent::MouseMove, from0 + (end - from0) * step / 6, Qt::NoButton, Qt::LeftButton);
    }
    send(QEvent::MouseMove, end, Qt::NoButton, Qt::LeftButton);
    m_tree->setProperty("testDragging", m_tree->dragging() ? 1 : 0);
    send(QEvent::MouseButtonRelease, end, Qt::LeftButton, Qt::NoButton);
    publishTestValues();
}

void ScenePanel::dragRowOnto(int fromAndTo) { dragRows(fromAndTo, 0); }

void ScenePanel::dragRowAbove(int fromAndTo) { dragRows(fromAndTo, -1); }

void ScenePanel::dragRowBelow(int fromAndTo) { dragRows(fromAndTo, 1); }

void ScenePanel::dropRowOnto(int fromAndTo) {
    QTreeWidgetItem* from = rowAt(fromAndTo / 1000);
    QTreeWidgetItem* to = rowAt(fromAndTo % 1000);
    if (from && to && !isCollection(from) && isCollection(to)) {
        dropRow(from, to, 0);
    }
}

void ScenePanel::dropRowBefore(int fromAndTo) {
    QTreeWidgetItem* from = rowAt(fromAndTo / 1000);
    QTreeWidgetItem* to = rowAt(fromAndTo % 1000);
    if (from && to && from != to && isPlaced(to) && isCollection(from) == isCollection(to)) {
        dropRow(from, to, -1);
    }
}

} // namespace pose
