// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file materiallist.h
 * @brief THE MATERIALS TAB's LIST (2026-12-23): the selected object's materials, one row each —
 *        a shaded ball in the material's own color, its name and an EYE — in a list box that
 *        keeps a few rows in view, with a grip under it to show more or fewer.
 *
 * It replaced the tab's material picker (a drop-down that showed one material at a time). What
 * it does, and nothing more — it holds no state of the scene's: it mirrors a MaterialView
 * (setView) and ASKS for every change, which the panel hands to the viewport:
 *
 *   a click         selects that material alone (its rows are shown in the tab)
 *   Ctrl + click    adds the material to the selection, or takes it out (the selection is never
 *                   empty): an edit on the tab then reaches every selected material, each its
 *                   own — selectionRequested
 *   Shift + click   selects every row from the ANCHOR to the one clicked, both included (with Ctrl
 *                   held too, adds them to the selection); the anchor is the row last clicked
 *                   plainly or with Ctrl, or the material selected alone by any other means (a
 *                   click in the viewport), and a Shift + click leaves it where it is — the
 *                   file browsers' rule. The rows between are the rows AS LISTED (sorted, and
 *                   the filter's hidden ones left out).
 *   a drag          sweeps the materials it passes over into the selection
 *   Ctrl + A        selects every material
 *   the eye         shows or hides the material (hidden: drawn in no pass, rendered by no
 *                   engine, under no click); on a selected row it shows or hides every selected
 *                   material — visibilityRequested
 *   a right-click   Select All, Show All, Hide Selected, Show Only Selected
 *   the filter      (the triangle at the bottom left) a field that keeps the rows whose names
 *                   hold what is typed, and an A-Z switch that lists them by name
 *   the grip        (":::::" at the bottom middle) dragged up or down, the list shows fewer or
 *                   more rows at once, stored in PREF_MATERIAL_LIST_ROWS
 *
 * A hidden material's row is dimmed and its eye shut. The ball is drawn on the CPU from the
 * material's look (MaterialListLook: its color — base color times the mean of its base-color
 * map — and how metallic and rough it is), cached by that look.
 *
 * For the scripted test the list carries the testId `materials.list` and the slots a `ui call`
 * reaches: clickMaterial, ctrlClickMaterial, shiftClickMaterial and toggleMaterialEye (each takes
 * a MATERIAL'S index, whatever row it stands on); its `testValue` is the number of selected
 * materials.
 */

#ifndef MATERIALLIST_H
#define MATERIALLIST_H

#include "materialparams.h"

#include <QList>
#include <QPixmap>
#include <QWidget>

#include <map>
#include <tuple>

class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QToolButton;

namespace pose {

class MaterialListView;

class MaterialList : public QWidget {
    Q_OBJECT

public:
    explicit MaterialList(QWidget* parent = nullptr);

    /// Mirrors @p view: the rows (rebuilt only when the names changed), each row's look, and the
    /// selection. Signals blocked: nothing here asks for a change.
    void setView(const MaterialView& view);

public slots:
    /// A plain click on material @p zone: it alone selected.
    void clickMaterial(int zone);
    /// A Ctrl + click on material @p zone: added to the selection, or taken out of it.
    void ctrlClickMaterial(int zone);
    /// A Shift + click on material @p zone: every row from the anchor to its row selected.
    void shiftClickMaterial(int zone);
    /// The eye of material @p zone: shown or hidden — every selected material with it when it is
    /// one of them.
    void toggleMaterialEye(int zone);
    /// Every material selected (Ctrl + A; the context menu). The int is the `ui` hook's.
    void selectAllMaterials(int unused = 0);

signals:
    /// The user asks for materials @p zones selected, @p active the one the tab shows.
    void selectionRequested(const QList<int>& zones, int active);
    /// The user asks for materials @p zones shown (@p hidden false) or hidden.
    void visibilityRequested(const QList<int>& zones, bool hidden);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    friend class MaterialListView;
    friend class MaterialListDelegate;

    /// The list's own selection read back and asked for (a click, a drag, the keys).
    void onListSelectionChanged();
    /// A Shift + click on the row of material @p zone: the rows from the anchor's to its, as
    /// listed, selected (@p add: with the selection as it is), @p zone the one shown.
    void selectRangeTo(int zone, bool add);
    /// The eye's rectangle in row rectangle @p row.
    static QRect eyeRect(const QRect& row);
    /// The ball picture for @p look, @p px logical pixels at @p dpr, cached.
    QPixmap ballFor(const MaterialListLook& look, int px, qreal dpr);
    /// The list's height for @p rows rows (and the rows the height shows).
    void setRowsShown(int rows);
    /// The filter field and the A-Z switch applied to the rows.
    void applyFilter();
    void showContextMenu(const QPoint& pos);
    /// The row that shows material @p zone (null for none).
    QListWidgetItem* itemOf(int zone) const;
    /// The materials the list has selected, ascending.
    QList<int> selectedZones() const;

    MaterialListView* m_list = nullptr;
    QToolButton*      m_filterToggle = nullptr; // the triangle at the bottom left: opens the filter row
    QWidget*          m_filterRow = nullptr;
    QLineEdit*        m_filter = nullptr;
    QToolButton*      m_sort = nullptr;         // A-Z: the rows by name
    QWidget*          m_grip = nullptr;         // the ":::::" the list is resized by
    int               m_rows = 6;               // the rows shown at once
    int               m_gripStartY = 0;         // a grip drag's press …
    int               m_gripStartRows = 0;      // … and the rows it began with
    bool              m_gripDragging = false;
    int               m_anchor = -1;            // the material a Shift + click's range starts from

    MaterialView                       m_view;
    std::vector<std::string>           m_names; // the rows' names as last built
    using BallKey = std::tuple<int, int, int, int, int, int>;
    std::map<BallKey, QPixmap>         m_balls;
};

} // namespace pose

#endif // MATERIALLIST_H
