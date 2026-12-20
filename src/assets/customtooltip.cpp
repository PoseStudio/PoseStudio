// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file customtooltip.cpp
 * @brief Implementation of CustomToolTip. See the header for what it is for.
 */

#include "customtooltip.h"
#include "constants.h"

#include <QEnterEvent>
#include <QGuiApplication>
#include <QLabel>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>

CustomToolTip::CustomToolTip(QWidget* parent) : QWidget(parent, Qt::ToolTip) {
    setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setAttribute(Qt::WA_ShowWithoutActivating);

    // The outer top-level widget is a transparent container; the styled label inside does the
    // actual drawing. Rendering the rounded/bordered CSS on a child rather than directly on a
    // top-level translucent window avoids the rectangular-background artifacts Qt otherwise
    // leaves around the rounded corners.
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);

    // Zero margins so the label fills the whole container.
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    textLabel = new QLabel(this);
    textLabel->setStyleSheet(
        "QLabel {"
        "  background-color: #1e1f22;"
        "  color: #e0e0e0;"
        "  border: 1px solid #3a3b3c;"
        "  border-radius: 4px;"
        "  padding: 6px 10px;"
        "  font-size: 13px;"
        "}"
    );

    layout->addWidget(textLabel);

    hideTimer = new QTimer(this);
    hideTimer->setSingleShot(true);
    connect(hideTimer, &QTimer::timeout, this, &CustomToolTip::hide);
}

void CustomToolTip::setText(const QString& text) {
    textLabel->setText(text);
}

void CustomToolTip::showNear(const QPoint& globalPos) {
    constexpr int kCursorGap = 15; // off the cursor, so the cursor does not instantly cover the card
    adjustSize();                  // the card's size for the text it now holds
    QPoint pos = globalPos + QPoint(kCursorGap, kCursorGap);

    const QScreen* screen = QGuiApplication::screenAt(globalPos);
    if (!screen) screen = QGuiApplication::primaryScreen();
    if (screen) {
        const QRect area = screen->availableGeometry();
        if (pos.x() + width() > area.right() + 1) pos.setX(globalPos.x() - kCursorGap - width());
        if (pos.y() + height() > area.bottom() + 1) pos.setY(globalPos.y() - kCursorGap - height());
        // (A card wider or taller than what is left on that side: its start is kept on the screen.)
        pos.setX(qMax(area.left(), pos.x()));
        pos.setY(qMax(area.top(), pos.y()));
    }
    move(pos);
    show();
}

void CustomToolTip::startHideTimer(int ms) { hideTimer->start(ms); }
void CustomToolTip::stopHideTimer() { hideTimer->stop(); }

void CustomToolTip::enterEvent(QEnterEvent* event) {
    stopHideTimer();
    QWidget::enterEvent(event);
}

void CustomToolTip::leaveEvent(QEvent* event) {
    startHideTimer(Constants::TOOLTIP_HIDE_DELAY_MS);
    QWidget::leaveEvent(event);
}
