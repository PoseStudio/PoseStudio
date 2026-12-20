// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file angledial.cpp
 * @brief Implementation of AngleDial. See angledial.h.
 */

#include "angledial.h"

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace pose {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kCoarseStep = 15.0; ///< Shift's step, in degrees

const QColor kField(0x2a, 0x2b, 0x2d);  ///< the field's background (#PropertyFileField's)
const QColor kBorder(0x4a, 0x4b, 0x4d); ///< its border
const QColor kHand(0xe0, 0xe0, 0xe0);   ///< the hand
const QColor kAccent(0x5b, 0x87, 0xcc); ///< Constants::COLOR_ACCENT: the border under the pointer, the hand's tip

double wrapped(double degrees) {
    double a = std::fmod(degrees, 360.0);
    if (a < 0.0) {
        a += 360.0;
    }
    return a >= 360.0 ? 0.0 : a;
}

} // namespace

AngleDial::AngleDial(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("AngleDial"));
    setCursor(Qt::PointingHandCursor);
    setFixedSize(sizeHint());
}

QSize AngleDial::sizeHint() const { return {26, 26}; }

void AngleDial::setAngle(double degrees) {
    const double a = wrapped(degrees);
    if (a == m_angle) {
        return;
    }
    m_angle = a;
    update();
}

void AngleDial::turnTo(int degrees) {
    emit dragStarted();
    const double a = wrapped(degrees);
    if (a != m_angle) {
        m_angle = a;
        update();
        emit angleChanged(m_angle);
    }
    emit dragFinished();
}

void AngleDial::pointAt(const QPointF& at, bool coarse) {
    const QPointF c = QRectF(rect()).center();
    const double  dx = at.x() - c.x();
    const double  dy = at.y() - c.y();
    if (std::hypot(dx, dy) < 2.0) {
        return; // (the middle points nowhere)
    }
    // 0 up, 90 to the right: the screen's y runs down.
    double a = std::atan2(dx, -dy) * 180.0 / kPi;
    a = coarse ? std::round(a / kCoarseStep) * kCoarseStep : std::round(a);
    a = wrapped(a);
    if (a != m_angle) {
        m_angle = a;
        update();
        emit angleChanged(m_angle);
    }
}

void AngleDial::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setOpacity(isEnabled() ? 1.0 : 0.4);
    const QRectF  box = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);
    const QPointF c = box.center();
    const double  r = box.width() / 2.0;
    painter.setPen(QPen(isEnabled() && (m_hover || m_dragging) ? kAccent : kBorder, 1.0));
    painter.setBrush(kField);
    painter.drawEllipse(box);
    const double  rad = m_angle * kPi / 180.0;
    const QPointF tip(c.x() + std::sin(rad) * (r - 3.5), c.y() - std::cos(rad) * (r - 3.5));
    painter.setPen(QPen(kHand, 1.6, Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(c, tip);
    painter.setPen(Qt::NoPen);
    painter.setBrush(kAccent);
    painter.drawEllipse(tip, 2.4, 2.4);
    painter.setBrush(kHand);
    painter.drawEllipse(c, 1.6, 1.6);
}

void AngleDial::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !isEnabled()) {
        QWidget::mousePressEvent(event);
        return;
    }
    m_dragging = true;
    emit dragStarted();
    pointAt(event->position(), event->modifiers().testFlag(Qt::ShiftModifier));
}

void AngleDial::mouseMoveEvent(QMouseEvent* event) {
    if (m_dragging) {
        pointAt(event->position(), event->modifiers().testFlag(Qt::ShiftModifier));
    }
}

void AngleDial::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !m_dragging) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    m_dragging = false;
    update();
    emit dragFinished();
}

void AngleDial::changeEvent(QEvent* event) {
    if (event->type() == QEvent::EnabledChange && !isEnabled() && m_dragging) {
        m_dragging = false; // (greyed in the middle of a gesture: the gesture ends)
        emit dragFinished();
    }
    QWidget::changeEvent(event);
}

void AngleDial::enterEvent(QEnterEvent* event) {
    m_hover = true;
    update();
    QWidget::enterEvent(event);
}

void AngleDial::leaveEvent(QEvent* event) {
    m_hover = false;
    update();
    QWidget::leaveEvent(event);
}

} // namespace pose
