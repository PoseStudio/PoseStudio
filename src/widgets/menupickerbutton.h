// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file menupickerbutton.h
 * @brief The app-standard "dropdown": a push button that opens a real QMenu of exclusive choices.
 *
 * PoseStudio deliberately does NOT use QComboBox for its pickers (the viewport's shading-mode
 * and view pickers, the Environment tab's backdrop-mode field). Setting any stylesheet on a
 * QComboBox makes its popup render item states inconsistently (the hover highlight paints as a
 * faint native tint no matter how the view/items are styled) and the popup repositions to align
 * the current row with the field. A QPushButton whose menu is a genuine QMenu looks and behaves
 * EXACTLY like the File/Edit/Help menus — colors, hover, spacing, top-down drop — for free,
 * because it inherits the global QMenu QSS (_menumanager.qss).
 *
 * This widget is that pattern packaged once: give it the choices, it builds an exclusive,
 * checkable action group, mirrors the current choice in the button caption, and emits
 * currentChanged(int) on a user pick. The field's LOOK is left to the caller (an object name
 * plus QSS or setStyleSheet), so the same widget serves the viewport strip's dark field and the
 * Environment tab's form field.
 */

#ifndef MENUPICKERBUTTON_H
#define MENUPICKERBUTTON_H

#include <QList>
#include <QPushButton>
#include <QString>

class QAction;
class QActionGroup;
class QMenu;

namespace pose {

/**
 * @class MenuPickerButton
 * @brief Button + exclusive QMenu, with the current choice shown as the caption.
 */
class MenuPickerButton : public QPushButton {
    Q_OBJECT
public:
    /// One menu entry.
    struct Item {
        QString label;                ///< Menu text; also the caption when chosen
        bool    separatorAfter = false; ///< Draw a separator under this entry (groups)
        QString toolTip;              ///< Optional tooltip (the menu opts into showing them)
        bool    enabled = true;       ///< A greyed entry says something and cannot be chosen
    };

    explicit MenuPickerButton(QWidget* parent = nullptr);

    /// Replaces the menu's entries. The current index resets to 0 (no signal).
    void setItems(const QList<Item>& items);

    /// Text placed before the caption — the viewport strip uses two spaces so a left-aligned
    /// caption keeps off the border (QPushButton ignores QSS padding-left for left-aligned text).
    void setCaptionPrefix(const QString& prefix);

    /// Programmatic selection: updates the check marks and the caption WITHOUT emitting
    /// currentChanged (mirrors external state — e.g. the camera view the user orbited into).
    void setCurrentIndex(int index);
    int currentIndex() const { return m_currentIndex; }

    /// Shows a caption that is not one of the items (e.g. "Perspective" once the camera leaves
    /// every named view). Every check mark is cleared; currentIndex() becomes -1.
    void setDetachedCaption(const QString& caption);

    /// Actions that are no choices — "Save Prompt As…" under a list of prompts — shown under a
    /// separator after the items, and kept there by every setItems(). Not checkable, never in the
    /// exclusive group, never the caption; the caller owns them (and wires their triggered()).
    void setTrailingActions(const QList<QAction*>& actions);

    /// The underlying menu, for per-picker styling (a stylesheet, a minimum width).
    QMenu* pickerMenu() const { return m_menu; }

    /// THE DARK FIELD's style sheet — the closed selector of the viewport strip's pickers and of
    /// the Render window's toolbar — for a picker whose object name is @p objectName, at least
    /// @p minWidthPx wide: the menu bar's surface (#252627) with a border, the selection fill
    /// (#314D7A) on hover, greyed text and border while disabled, the caption left of the drop
    /// arrow like a combo field's. (The menus spell the same colors in _menumanager.qss — a
    /// style sheet file cannot read a C++ constant — so change them together.) No cursor
    /// override: Windows applications keep the standard arrow over buttons. A picker in a
    /// properties tab is styled by the tab's own sheet instead (propertyrows::stylePickerField).
    static QString fieldStyle(const QString& objectName, int minWidthPx);

    /// A CAPTION THAT DOES NOT FIT IS ELIDED (2026-12-16): the field asks for the whole caption's
    /// width (sizeHint) and can be given less (minimumSizeHint) — a long entry, a graphics card's
    /// name or a model file's, then ends in "…" where it widened its column (the Render window's
    /// tab scrolled sideways). The caption itself is caption().
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    QString caption() const { return m_caption; }

signals:
    /// The user picked an entry (never emitted by setCurrentIndex).
    void currentChanged(int index);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void updateCaption();
    void setCaption(const QString& caption); ///< the whole caption, shown elided as the width asks
    void showCaption();                      ///< … the caption shown, elided to the room there is

    void appendTrailingActions();

    QList<Item>   m_items;
    QList<QAction*> m_trailing;
    QMenu*        m_menu = nullptr;
    QActionGroup* m_group = nullptr;
    QString       m_prefix;
    int           m_currentIndex = -1;
    QString       m_caption;
};

} // namespace pose

#endif // MENUPICKERBUTTON_H
