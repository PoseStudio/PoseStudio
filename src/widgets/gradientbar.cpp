// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file gradientbar.cpp
 * @brief Implementation of GradientBar. See gradientbar.h.
 */

#include "gradientbar.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace pose {

namespace {

constexpr double kHandleWidth = 10.0;  ///< a handle's tab, across
constexpr double kBarHeight = 14.0;    ///< the gradient's bar, top to bottom
constexpr double kDragStartPx = 3.0;   ///< what a press must move before it is a drag (less: a click)
constexpr double kHandleReach = 3.0;   ///< how far beside its tab a press still takes a handle

const QColor kBorder(0x4a, 0x4b, 0x4d);   ///< the field's border (#PropertyFileField's)
const QColor kRing(0xe0, 0xe0, 0xe0);     ///< a handle's ring
const QColor kAccent(0x5b, 0x87, 0xcc);   ///< Constants::COLOR_ACCENT: a handle under the pointer

/// How far from color 1 toward color 2 a place @p t (0..1 along the bar) lies: backdropimage.h's
/// ColorFill rule, so the bar shows what the backdrop draws.
double shareAt(double t, double start, double end) {
    const double span = end - start;
    if (std::abs(span) < 1.0e-6) {
        return (span >= 0.0 ? t >= start : t < start) ? 1.0 : 0.0;
    }
    return std::clamp((t - start) / span, 0.0, 1.0);
}

} // namespace

GradientBar::GradientBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("GradientBar"));
    setMouseTracking(true); // (the hover ring and the cursor over a handle)
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize GradientBar::sizeHint() const { return {180, 30}; }
QSize GradientBar::minimumSizeHint() const { return {80, 30}; }

void GradientBar::setColors(const QColor& first, const QColor& second) {
    if (first == m_color[0] && second == m_color[1]) {
        return;
    }
    m_color[0] = first;
    m_color[1] = second;
    update();
}

void GradientBar::setStops(double start, double end) {
    start = std::clamp(start, 0.0, 100.0);
    end = std::clamp(end, 0.0, 100.0);
    if (start == m_stop[0] && end == m_stop[1]) {
        return;
    }
    m_stop[0] = start;
    m_stop[1] = end;
    update();
}

QRectF GradientBar::barRect() const {
    // The handles' tabs at 0 and 100 lie within the widget: the bar is inset by half a tab.
    const double inset = kHandleWidth / 2.0 + 1.0;
    return {inset, (height() - kBarHeight) / 2.0, std::max(1.0, width() - 2.0 * inset), kBarHeight};
}

double GradientBar::xOf(double percent) const {
    const QRectF bar = barRect();
    return bar.left() + percent / 100.0 * bar.width();
}

double GradientBar::percentAt(double x, bool fine) const {
    const QRectF bar = barRect();
    const double percent = std::clamp((x - bar.left()) / bar.width() * 100.0, 0.0, 100.0);
    return fine ? std::round(percent * 10.0) / 10.0 : std::round(percent);
}

int GradientBar::handleAt(double x) const {
    const double reach = kHandleWidth / 2.0 + kHandleReach;
    const double d0 = std::abs(x - xOf(m_stop[0]));
    const double d1 = std::abs(x - xOf(m_stop[1]));
    if (std::min(d0, d1) > reach) {
        return -1;
    }
    if (std::abs(d0 - d1) < 0.5) {
        // The two tabs on one another (stops that meet): the left half takes the one whose color
        // lies to the left of the edge, the right half the other.
        const int left = m_stop[0] <= m_stop[1] ? 0 : 1;
        return x < xOf(m_stop[0]) ? left : 1 - left;
    }
    return d0 < d1 ? 0 : 1;
}

void GradientBar::moveStop(int stop, double percent) {
    percent = std::clamp(percent, 0.0, 100.0);
    if (m_stop[stop] == percent) {
        return;
    }
    m_stop[stop] = percent;
    update();
    emit stopsChanged(m_stop[0], m_stop[1]);
}

void GradientBar::moveStartTo(int percent) {
    emit dragStarted();
    moveStop(0, percent);
    emit dragFinished();
}

void GradientBar::moveEndTo(int percent) {
    emit dragStarted();
    moveStop(1, percent);
    emit dragFinished();
}

void GradientBar::paintEvent(QPaintEvent* /*event*/) {
    QPainter     painter(this);
    const QRectF bar = barRect();
    const bool   on = isEnabled();
    painter.setOpacity(on ? 1.0 : 0.4);

    // The gradient, a column at a time in the backdrop's own blend (display values).
    QPainterPath outline;
    outline.addRoundedRect(bar, 3.0, 3.0);
    painter.save();
    painter.setClipPath(outline);
    const int    left = static_cast<int>(std::floor(bar.left()));
    const int    right = static_cast<int>(std::ceil(bar.right()));
    const double start = m_stop[0] / 100.0;
    const double end = m_stop[1] / 100.0;
    for (int x = left; x < right; ++x) {
        const double t = (x + 0.5 - bar.left()) / bar.width();
        const double s = shareAt(t, start, end);
        const QColor c = QColor::fromRgbF(static_cast<float>(m_color[0].redF() + (m_color[1].redF() - m_color[0].redF()) * s),
                                          static_cast<float>(m_color[0].greenF() + (m_color[1].greenF() - m_color[0].greenF()) * s),
                                          static_cast<float>(m_color[0].blueF() + (m_color[1].blueF() - m_color[0].blueF()) * s));
        painter.fillRect(QRectF(x, bar.top(), 1.0, bar.height()), c);
    }
    painter.restore();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(kBorder, 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(bar.adjusted(0.5, 0.5, -0.5, -0.5), 3.0, 3.0);

    // The handles: a rounded tab in each color — the one under the pointer (or held) drawn last,
    // on top, ringed in the accent.
    const int top = m_pressed >= 0 ? m_pressed : m_hover;
    const int order[2] = {top == 0 ? 1 : 0, top == 0 ? 0 : 1};
    for (const int stop : order) {
        const double x = xOf(m_stop[stop]);
        const QRectF tab(x - kHandleWidth / 2.0, 2.0, kHandleWidth, height() - 4.0);
        const bool   lit = on && (stop == m_pressed || (m_pressed < 0 && stop == m_hover));
        painter.setPen(QPen(QColor(0x1e, 0x1f, 0x20), 3.0)); // (a dark rim: the ring reads on any color)
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(tab, 3.0, 3.0);
        painter.setPen(QPen(lit ? kAccent : kRing, 1.5));
        painter.setBrush(m_color[stop]);
        painter.drawRoundedRect(tab, 3.0, 3.0);
    }
}

void GradientBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !isEnabled()) {
        QWidget::mousePressEvent(event);
        return;
    }
    m_pressed = handleAt(event->position().x());
    m_pressX = event->position().x();
    m_dragging = false;
    update();
}

void GradientBar::mouseMoveEvent(QMouseEvent* event) {
    const double x = event->position().x();
    if (m_pressed < 0) {
        const int hover = isEnabled() ? handleAt(x) : -1;
        if (hover != m_hover) {
            m_hover = hover;
            setCursor(hover >= 0 ? Qt::SizeHorCursor : Qt::ArrowCursor);
            update();
        }
        return;
    }
    if (!m_dragging && std::abs(x - m_pressX) >= kDragStartPx) {
        m_dragging = true;
        emit dragStarted();
    }
    if (m_dragging) {
        moveStop(m_pressed, percentAt(x, event->modifiers().testFlag(Qt::ShiftModifier)));
    }
}

void GradientBar::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || m_pressed < 0) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    const int  stop = m_pressed;
    const bool dragged = m_dragging;
    m_pressed = -1;
    m_dragging = false;
    update();
    if (dragged) {
        emit dragFinished();
    } else {
        emit stopClicked(stop);
    }
}

void GradientBar::leaveEvent(QEvent* event) {
    if (m_pressed < 0 && m_hover >= 0) {
        m_hover = -1;
        update();
    }
    QWidget::leaveEvent(event);
}

void GradientBar::changeEvent(QEvent* event) {
    if (event->type() == QEvent::EnabledChange && !isEnabled() && m_pressed >= 0) {
        // Greyed in the middle of a drag: the drag ends (the owner's bracket with it).
        const bool dragged = m_dragging;
        m_pressed = -1;
        m_dragging = false;
        if (dragged) {
            emit dragFinished();
        }
    }
    QWidget::changeEvent(event);
}

} // namespace pose
