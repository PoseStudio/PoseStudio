// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file menupickerbutton.cpp
 * @brief Implementation of MenuPickerButton. See menupickerbutton.h.
 */

#include "menupickerbutton.h"

#include <QAction>
#include <QActionGroup>
#include <QEvent>
#include <QFontMetrics>
#include <QMenu>
#include <QStyle>
#include <QStyleOptionButton>

#include <algorithm>

namespace pose {

MenuPickerButton::MenuPickerButton(QWidget* parent) : QPushButton(parent) {
    m_menu = new QMenu(this);
    m_group = new QActionGroup(m_menu);
    m_group->setExclusive(true);
    setMenu(m_menu); // QPushButton drops the menu straight down from the button
    // (A button's own policy makes its size hint its minimum: a field that may be given less —
    // and elide its caption, showCaption — needs a policy that lets a layout shrink it.)
    setSizePolicy(QSizePolicy::Preferred, sizePolicy().verticalPolicy());
}

QString MenuPickerButton::fieldStyle(const QString& objectName, int minWidthPx) {
    return QStringLiteral("#%1 { background-color: #252627; color: #e8e8ea; border: 1px solid #555555;"
                          "  border-radius: 4px; padding: 5px 10px; min-width: %2px; font-size: 12px; text-align: left; }"
                          "#%1:hover { background-color: #314D7A; color: #ffffff; }"
                          "#%1:disabled { color: #777777; border-color: #3a3b3c; }"
                          "#%1::menu-indicator { subcontrol-position: right center; subcontrol-origin: padding; right: 8px; }")
        .arg(objectName)
        .arg(minWidthPx);
}

void MenuPickerButton::setItems(const QList<Item>& items) {
    // Rebuild from scratch: the actions are owned by the menu, the group only references them.
    // (The trailing actions are the caller's: taken out, never deleted.)
    const QList<QAction*> old = m_menu->actions();
    for (QAction* action : old) {
        m_menu->removeAction(action);
        if (m_trailing.contains(action)) {
            continue;
        }
        m_group->removeAction(action);
        action->deleteLater();
    }
    m_items = items;

    bool anyToolTip = false;
    for (int i = 0; i < m_items.size(); ++i) {
        const Item& item = m_items.at(i);
        QAction* action = m_menu->addAction(item.label);
        action->setCheckable(true);
        action->setEnabled(item.enabled);
        if (!item.toolTip.isEmpty()) {
            action->setToolTip(item.toolTip);
            anyToolTip = true;
        }
        m_group->addAction(action);
        connect(action, &QAction::triggered, this, [this, i]() {
            // A user pick: mirror it in the caption, then tell the owner. Re-picking the current
            // entry still emits — owners treat it as a no-op change (undo registers nothing).
            m_currentIndex = i;
            updateCaption();
            emit currentChanged(i);
        });
        if (item.separatorAfter) m_menu->addSeparator();
    }
    appendTrailingActions();
    for (const QAction* action : std::as_const(m_trailing)) {
        anyToolTip = anyToolTip || !action->toolTip().isEmpty();
    }
    // QMenu shows action tooltips only when opted in.
    m_menu->setToolTipsVisible(anyToolTip);

    m_currentIndex = m_items.isEmpty() ? -1 : 0;
    setCurrentIndex(m_currentIndex);
}

void MenuPickerButton::setTrailingActions(const QList<QAction*>& actions) {
    for (QAction* action : std::as_const(m_trailing)) {
        m_menu->removeAction(action);
    }
    m_trailing = actions;
    // The menu built again around them, the choice kept (silently).
    const int current = m_currentIndex;
    setItems(m_items);
    setCurrentIndex(current);
}

void MenuPickerButton::appendTrailingActions() {
    if (m_trailing.isEmpty()) {
        return;
    }
    if (!m_menu->actions().isEmpty() && !m_menu->actions().constLast()->isSeparator()) {
        m_menu->addSeparator();
    }
    for (QAction* action : std::as_const(m_trailing)) {
        m_menu->addAction(action);
    }
}

void MenuPickerButton::setCaptionPrefix(const QString& prefix) {
    m_prefix = prefix;
    updateCaption();
}

void MenuPickerButton::setCurrentIndex(int index) {
    if (index < 0 || index >= m_items.size()) index = -1;
    m_currentIndex = index;
    // setChecked never re-fires triggered, so this can't loop back into currentChanged.
    const QList<QAction*> actions = m_group->actions();
    for (int i = 0; i < actions.size(); ++i) actions.at(i)->setChecked(i == index);
    updateCaption();
}

void MenuPickerButton::setDetachedCaption(const QString& caption) {
    m_currentIndex = -1;
    const QList<QAction*> actions = m_group->actions();
    for (QAction* action : actions) action->setChecked(false);
    setCaption(m_prefix + caption);
}

void MenuPickerButton::updateCaption() {
    if (m_currentIndex >= 0 && m_currentIndex < m_items.size()) {
        setCaption(m_prefix + m_items.at(m_currentIndex).label);
    }
}

namespace {

/// The room the drop arrow takes beside the caption (both field styles draw it in the padding's
/// right part, about this wide), and the least of a caption shown however narrow the field.
constexpr int kIndicatorRoom = 14;
const QString kLeastCaption = QStringLiteral("Mm\u2026");

} // namespace

void MenuPickerButton::setCaption(const QString& caption) {
    m_caption = caption;
    showCaption();
    updateGeometry(); // (the width the whole caption asks for: sizeHint)
}

void MenuPickerButton::showCaption() {
    QStyleOptionButton option;
    initStyleOption(&option);
    int room = style()->subElementRect(QStyle::SE_PushButtonContents, &option, this).width() - kIndicatorRoom;
    if (!icon().isNull()) {
        room -= iconSize().width() + 4;
    }
    const QString shown = room > 0 ? fontMetrics().elidedText(m_caption, Qt::ElideRight, room) : m_caption;
    if (text() != shown) {
        QPushButton::setText(shown);
    }
}

QSize MenuPickerButton::sizeHint() const {
    // (QPushButton's own hint is of the text shown: the whole caption's width in its place.)
    QSize hint = QPushButton::sizeHint();
    const QFontMetrics metrics = fontMetrics();
    hint.rwidth() += std::max(0, metrics.horizontalAdvance(m_caption) - metrics.horizontalAdvance(text()));
    return hint;
}

QSize MenuPickerButton::minimumSizeHint() const {
    const QSize whole = sizeHint();
    const QFontMetrics metrics = fontMetrics();
    const int least = whole.width() - metrics.horizontalAdvance(m_caption) + metrics.horizontalAdvance(kLeastCaption);
    return {std::min(whole.width(), least), whole.height()};
}

void MenuPickerButton::resizeEvent(QResizeEvent* event) {
    QPushButton::resizeEvent(event);
    showCaption();
}

void MenuPickerButton::changeEvent(QEvent* event) {
    QPushButton::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
        showCaption();
    }
}

} // namespace pose
