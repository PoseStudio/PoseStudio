// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/*
 * THE SCENE PANEL — everything in the scene, as a tree (above the side panel's tabs; main.cpp).
 *
 * One row per thing: the COLLECTIONS the scene is organized in (the first one always there, more
 * added by the user — every one beside the others, none inside another), and in them the scene's
 * OBJECTS — figures, objects, nulls, Gaussian splat scenes, lights, cameras — each with an icon
 * saying what it is. A
 * figure's row opens to the hair fitted onto her and to her BONES, as the tree her skeleton is.
 *
 * What a row does:
 *   - a CLICK selects what it stands for, exactly as a click in the viewport or a tab would (a
 *     figure becomes the one being posed, a bone her selected joint, a light the Lights tab's, a
 *     camera the Camera tab's); a selection made anywhere else is shown here. SEVERAL ROWS are
 *     selected with Ctrl + click (one more, or one fewer) and Shift + click (a run of rows): the
 *     scene's selection follows one of them — the row clicked last — and the others are what the
 *     panel's switches, its drag, its menu and Delete act on together; several BONE rows of one
 *     figure are her joint group, as Shift + click makes it in the viewport;
 *   - the EYE shows or hides it in the viewport, the PICTURE includes it in a render or leaves it
 *     out — separately; a collection's switches go for everything in it (rows hidden from above
 *     are drawn dim, their own switches kept);
 *   - a DRAG moves it: among its neighbours (the order is the user's), or into another collection
 *     (dropped on that collection's row); a collection is dragged among the collections;
 *   - F2 or a double-click RENAMES it; Delete deletes it; a right-click has the rest.
 *
 * The list can be shown in the user's own order (Manual), by name, or by kind — a way of LOOKING
 * at it (a preference), which changes nothing of the scene.
 *
 * WHERE THE TRUTH IS: in the viewport's window (VulkanWindow, vulkanwindow_outline.cpp; reached
 * through ViewportWidget). This widget keeps no state of the scene: it shows the OutlineView it is
 * handed whenever sceneOutlineChanged says it differs, and every edit is a call to the viewport —
 * one undo step each — whose result comes back the same way. What IS the panel's own: which rows
 * are open, the sort mode, a collection's being the current row (a collection selects nothing in
 * the scene), and the rows selected BESIDE the one the scene's selection follows.
 *
 * THE SCRIPTED TESTS drive it through its slots (`ui call scene.panel 0 <slot> <n>`): a row is
 * named by its place among the rows that are showing, top to bottom from 0.
 */

#pragma once

#include "sceneoutline.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QWidget>

class QLabel;
class QPoint;
class QToolButton;
class QVBoxLayout;
class QTreeWidgetItem;

namespace pose {

class MenuPickerButton;
class SceneTree;
class ViewportWidget;

class ScenePanel : public QWidget {
    Q_OBJECT

public:
    /// How the rows of a collection are listed.
    enum class Sort { Manual = 0, Name = 1, Kind = 2 };

    explicit ScenePanel(ViewportWidget* viewport, QWidget* parent = nullptr);

public slots:
    /// Re-reads the outline and shows it (the rows rebuilt only when they differ).
    void refresh();

    // -- what the user's hand does, by the row's place among the rows showing (the tests' door) --
    /// A CLICK WITH THE MOUSE on row @p row's name — a press and a release sent as mouse events
    /// through the tree's own handlers: plain (the row selected alone), with Ctrl (added to the
    /// rows selected, or taken out), with Shift (the run of rows from the anchor to it), with
    /// both (that run added); and a press of the RIGHT button (what asks for the row's menu).
    void clickRow(int row);
    void ctrlClickRow(int row);
    void shiftClickRow(int row);
    void ctrlShiftClickRow(int row);
    void rightPressRow(int row);
    /// The menu's Expand All / Collapse All asked on row @p row: that row and EVERYTHING under it
    /// opened (a figure's bones made and opened too) or closed, nothing else touched. -1: on no
    /// row — the whole list.
    void expandAllUnder(int row);
    void collapseAllUnder(int row);
    /// A click on row @p row's eye / its picture: that switch turned over.
    void toggleViewportRow(int row);
    void toggleRenderRow(int row);
    void toggleSelectRow(int row);
    /// Row @p row opened / closed.
    void expandRow(int row);
    void collapseRow(int row);
    /// A DRAG WITH THE MOUSE, as a hand makes it — a press on one row's name, moves, a release
    /// over another row (its middle / its upper edge / its lower edge) — sent as mouse events
    /// through the tree's own handlers. @p fromAndTo is `from * 1000 + to`, both by place.
    void dragRowOnto(int fromAndTo);
    void dragRowAbove(int fromAndTo);
    void dragRowBelow(int fromAndTo);
    /// The same drops made directly (no mouse): one row dropped ON a collection (into it, last) or
    /// BEFORE another row (among that row's neighbours, in its place).
    void dropRowOnto(int fromAndTo);
    void dropRowBefore(int fromAndTo);

    /// A new collection — beside the others, after the last — which becomes the current row.
    void newCollection();
    /// The current row renamed to @p name (what the inline editor's Enter does).
    void renameCurrent(const QString& name);
    /// The inline editor opened on the current row (F2).
    void beginRename();
    /// What the SELECTED rows stand for deleted (a collection: taken away, what was in it going
    /// to the first collection; never the first collection itself; a bone: nothing).
    void deleteCurrent();
    /// The camera of the current row looked through.
    void lookThroughCurrent();
    /// The sort mode (a Sort as a number), stored as a preference.
    void setSortMode(int mode);

private:
    friend class SceneTree;
    friend class SceneRowDelegate;

    void buildHeader(QVBoxLayout* column);
    /// The rows made from m_view, with what was open still open — and, with @p keepSelection, the
    /// rows that were selected selected again (found by key).
    void rebuild(bool keepSelection);
    /// THE SCENE'S SELECTION SHOWN: its row made the current one and selected, her selected
    /// joints' rows with it (their ancestors opened, with @p revealJoints), every other bone row
    /// deselected, and the user's other selected rows kept or let go (scenepanel.cpp, THE SELECTION).
    void syncSelection(bool revealJoints = true);
    /// THE ROWS' SELECTION TAKEN TO THE SCENE, after the user changed it (a click, a key): the
    /// scene selects what the primary row stands for. @p force: also where the rows selected are
    /// the same as before (a click on the row that is selected already).
    void onSelectionEdited(bool force);
    /// A mouse press's part of the selection (@p row null: on no row), and its release's.
    void pressSelect(QTreeWidgetItem* row, bool left, Qt::KeyboardModifiers held);
    void releaseSelect(QTreeWidgetItem* row);
    /// The selected rows as listed, top to bottom; and the PRIMARY one — the current row if it is
    /// selected, else the first selected (null: none).
    QList<QTreeWidgetItem*> selectedRows() const;
    QTreeWidgetItem*        primaryRow() const;
    QString                 selectionSignature() const;
    void                    setCurrentRow(QTreeWidgetItem* row);
    void                    selectAlone(QTreeWidgetItem* row);
    /// The selected rows that a closed row hides are let go.
    void dropHiddenSelection();
    /// @p row and everything under it opened or closed (the rows only; setOpenUnder is the edit).
    void openSubtree(QTreeWidgetItem* row, bool open);
    /// Expand All / Collapse All under @p rows (none: the whole list).
    void setOpenUnder(const QList<QTreeWidgetItem*>& rows, bool open);
    /// A scripted click's one body.
    void pressRow(int row, Qt::MouseButton button, Qt::KeyboardModifiers held);
    /// The bones of the figure at @p figureRow built under it (once; asked for when it is opened).
    void buildBones(QTreeWidgetItem* figureRow);
    /// The tree as a drop left it read back, and the viewport asked to make the outline so.
    void commitArrangement();
    void onRowRenamed(QTreeWidgetItem* row);
    void onRowOpened(QTreeWidgetItem* row, bool open);
    void toggleSwitch(QTreeWidgetItem* row, OutlineSwitch which);
    /// The rows a drag that began on the row known by @p key takes: that row, and with it every
    /// selected row of its kind (objects, or collections) that can be moved, as listed. Empty
    /// where the row is gone or cannot be moved.
    QList<QTreeWidgetItem*> dragRowsFor(const QString& key) const;
    /// A drag's drop: @p rows put INTO collection row @p target (@p where 0, last) or before /
    /// after @p target among its neighbours (-1 / +1; collection rows among the collections), in
    /// their order — the rows moved and selected again (@p pressed the current one), then the
    /// scene asked to follow (commitArrangement). dropRow: one row.
    void dropRows(const QList<QTreeWidgetItem*>& rows, QTreeWidgetItem* pressed, QTreeWidgetItem* target, int where);
    void dropRow(QTreeWidgetItem* row, QTreeWidgetItem* target, int where);
    /// Object row @p row taken out of where it is and put into collection row @p into at
    /// @p index — the ROWS only (a drop's first half).
    void moveRow(QTreeWidgetItem* row, QTreeWidgetItem* into, int index);
    /// The row known by @p key (scenepanel.cpp's keys); null if it is not among the rows made.
    QTreeWidgetItem* rowByKey(const QString& key) const;
    /// Whether the rows are shown in the user's own order (a drop between two rows means a place).
    bool manualOrder() const;
    /// The scripted drags' one body: @p part -1 / 0 / +1 = the target row's upper edge / middle / lower edge.
    void dragRows(int fromAndTo, int part);
    void showRowMenu(const QPoint& at);
    /// Row @p row by its place among the rows showing; null if there is none.
    QTreeWidgetItem* rowAt(int row) const;
    void             publishTestValues();

    ViewportWidget*   m_viewport = nullptr;
    SceneTree*        m_tree = nullptr;
    MenuPickerButton* m_sort = nullptr;
    QToolButton*      m_addCollection = nullptr;
    QLabel*           m_title = nullptr;

    OutlineView   m_view;              // what is shown
    bool          m_built = false;     // the rows have been made at least once
    bool          m_building = false;  // the rows are being made, or the selection mirrored: no row signal is the user's
    Sort          m_sortMode = Sort::Manual;
    QSet<QString> m_open;              // the keys of the rows that are open
    QSet<QString> m_known;             // the keys of the collections met (a new one starts open)
    /// A COLLECTION as the current row: its id (-1: none), and the scene's selection as it stood
    /// when it was made current — the row stays the collection's until that selection changes.
    int              m_currentCollection = -1;
    OutlineSelection m_selectionAtCollection;
    bool             m_refreshQueued = false;
    // -- the rows selected (scenepanel.cpp, THE SELECTION) --
    QString          m_anchor;             // the key of the row a Shift + click runs from
    QString          m_releaseAlone;       // a press on one of several selected rows: selected alone at its release
    QString          m_selectionSignature; // the rows selected as last taken to, or shown from, the scene
    OutlineSelection m_syncedSelection;    // the scene's selection as syncSelection last showed it
    bool             m_ownEdit = false;    // the sync under way follows the panel's own edit: the other rows stay
    bool             m_syncWanted = false; // the next refresh shows the selection whatever it finds changed
};

} // namespace pose
