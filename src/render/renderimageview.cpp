// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderimageview.cpp
 * @brief The Render window's picture area. See renderimageview.h.
 *
 * COORDINATES. The picture's own pixels are "picture pixels"; the widget is laid out in Qt's
 * logical pixels, of which the screen has devicePixelRatio() device pixels each. A zoom is in
 * DEVICE pixels a picture pixel (so 100 % is pixel for pixel on any screen): a picture pixel is
 * scale() / devicePixelRatio() logical pixels wide.
 */

#include "renderimageview.h"

#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace pose {

namespace {

/// The margin kept round the fitted picture, each side (logical pixels).
constexpr int kFitMargin = 8;
/// One wheel notch: the zoom times or over this.
constexpr double kZoomStep = 1.25;
/// The checkerboard's cell (logical pixels) and its two greys, under a transparent picture.
constexpr int kCheckerCell = 10;

/// The checkerboard as a brush: a tile of two cells by two, drawn once.
QBrush checkerBrush() {
    static const QPixmap tile = [] {
        QPixmap  pixmap(2 * kCheckerCell, 2 * kCheckerCell);
        QPainter painter(&pixmap);
        const QColor light(0x4a, 0x4b, 0x4d);
        const QColor dark(0x38, 0x39, 0x3b);
        painter.fillRect(0, 0, 2 * kCheckerCell, 2 * kCheckerCell, dark);
        painter.fillRect(0, 0, kCheckerCell, kCheckerCell, light);
        painter.fillRect(kCheckerCell, kCheckerCell, kCheckerCell, kCheckerCell, light);
        return pixmap;
    }();
    return QBrush(tile);
}

} // namespace

RenderImageView::RenderImageView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("RenderImageView"));
    setProperty("testId", QStringLiteral("render.view"));
    setProperty("testValue", 0); // (the zoom in percent, for a script's `uivalue.render.view.0`)
    setMinimumSize(320, 200);
    setFocusPolicy(Qt::ClickFocus); // (a click on the picture takes the focus out of a prompt box: the window's keys work)
}

void RenderImageView::setImage(const QImage& image, bool transparent) {
    // The zoom is kept for a picture of the size the last one had (the file comment); a picture
    // of another size is fitted. (No picture — a render that has not shown its first pixels —
    // forgets nothing: the next render is most often of the same size.)
    if (!image.isNull() && image.size() != m_pictureSize) {
        m_pictureSize = image.size();
        m_fitted = true;
        m_panning = false;
    }
    m_image = image;
    m_transparent = transparent;
    if (m_image.isNull()) {
        m_cache = QPixmap();
        m_cacheKey = 0;
        m_panning = false;
    } else {
        clampCentre();
    }
    announce();
}

void RenderImageView::setHint(const QString& hint) {
    if (m_hint != hint) {
        m_hint = hint;
        update();
    }
}

int RenderImageView::zoomPercent() const {
    return m_image.isNull() ? 0 : static_cast<int>(std::lround(scale() * 100.0));
}

double RenderImageView::fitScale() const {
    if (m_image.isNull()) {
        return 1.0;
    }
    const double ratio = devicePixelRatioF();
    const double roomW = std::max(1, width() - 2 * kFitMargin) * ratio;
    const double roomH = std::max(1, height() - 2 * kFitMargin) * ratio;
    return std::min(roomW / m_image.width(), roomH / m_image.height());
}

QPointF RenderImageView::origin() const {
    const double perPixel = scale() / devicePixelRatioF(); // logical pixels a picture pixel
    const QPointF middle(width() * 0.5, height() * 0.5);
    if (m_fitted) {
        return middle - QPointF(m_image.width() * perPixel * 0.5, m_image.height() * perPixel * 0.5);
    }
    return middle - m_centre * perPixel;
}

void RenderImageView::clampCentre() {
    if (m_image.isNull()) {
        return;
    }
    m_centre.setX(std::clamp(m_centre.x(), 0.0, static_cast<double>(m_image.width())));
    m_centre.setY(std::clamp(m_centre.y(), 0.0, static_cast<double>(m_image.height())));
}

void RenderImageView::announce() {
    setProperty("testValue", zoomPercent());
    // (A hand over a picture that can be panned; the plain pointer over a fitted one.)
    if (m_image.isNull() || m_fitted) {
        unsetCursor();
    } else {
        setCursor(m_panning ? Qt::ClosedHandCursor : Qt::OpenHandCursor);
    }
    update();
    emit zoomChanged();
}

void RenderImageView::zoomTo(double wanted, const QPointF& anchor) {
    if (m_image.isNull()) {
        return;
    }
    const double fit = fitScale();
    // The range: out to the fitted picture (or to actual size, for a picture so small that it is
    // ENLARGED when fitted), in to kMostZoom.
    const double least = std::min(fit, 1.0);
    const double most = std::max(kMostZoom, fit);
    const double target = std::clamp(wanted, least, most);
    // The picture point under the anchor stays under it.
    const double  ratio = devicePixelRatioF();
    const QPointF under = (anchor - origin()) * ratio / scale();
    if (fit <= 1.0 && target <= fit * 1.0001) {
        m_fitted = true; // (zoomed all the way out: the view follows the window's size again)
        m_panning = false;
    } else {
        m_fitted = false;
        m_scale = target;
        const QPointF middle(width() * 0.5, height() * 0.5);
        m_centre = under - (anchor - middle) * ratio / m_scale;
        clampCentre();
    }
    announce();
}

void RenderImageView::zoomToFit() {
    if (!m_fitted) {
        m_fitted = true;
        m_panning = false;
        announce();
    }
}

void RenderImageView::zoomActual() {
    if (m_image.isNull()) {
        return;
    }
    if (std::abs(fitScale() - 1.0) < 1.0e-4) {
        zoomToFit(); // (the fitted picture IS at actual size)
        return;
    }
    // The picture point at the view's middle stays there (the picture's own middle, from the
    // fitted picture). Set directly, not through zoomTo's range: actual size is always allowed.
    const QPointF middle(width() * 0.5, height() * 0.5);
    const QPointF under = (middle - origin()) * devicePixelRatioF() / scale();
    m_fitted = false;
    m_scale = 1.0;
    m_centre = under;
    clampCentre();
    announce();
}

void RenderImageView::zoomStep(int steps) {
    if (steps != 0) {
        zoomTo(scale() * std::pow(kZoomStep, steps), QPointF(width() * 0.5, height() * 0.5));
    }
}

void RenderImageView::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), QColor(0x14, 0x15, 0x16));
    if (m_image.isNull()) {
        painter.setPen(QColor(0x8a, 0x8b, 0x8e));
        painter.drawText(rect().adjusted(24, 24, -24, -24), Qt::AlignCenter | Qt::TextWordWrap, m_hint);
        return;
    }
    const double ratio = devicePixelRatioF();
    const double zoom = scale();
    const double perPixel = zoom / ratio;
    // (The corner on a whole device pixel: a picture drawn pixel for pixel stays sharp.)
    const QPointF corner = origin();
    const QPointF snapped(std::round(corner.x() * ratio) / ratio, std::round(corner.y() * ratio) / ratio);
    const QRectF  target(snapped, QSizeF(m_image.width() * perPixel, m_image.height() * perPixel));
    const QRectF  visible = target.intersected(QRectF(rect()));
    if (visible.isEmpty()) {
        return;
    }
    if (m_transparent) {
        painter.setBrushOrigin(target.topLeft());
        painter.fillRect(visible, checkerBrush());
    }
    if (zoom < 1.0) {
        // REDUCED: scaled once with an area filter and kept (the file comment).
        const QSize size(std::max(1, static_cast<int>(std::lround(m_image.width() * zoom))),
                         std::max(1, static_cast<int>(std::lround(m_image.height() * zoom))));
        if (m_cacheKey != m_image.cacheKey() || m_cacheSize != size || m_cache.isNull()) {
            m_cache = QPixmap::fromImage(m_image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
            m_cache.setDevicePixelRatio(ratio);
            m_cacheKey = m_image.cacheKey();
            m_cacheSize = size;
        }
        painter.drawPixmap(target.topLeft(), m_cache);
        return;
    }
    // AT ACTUAL SIZE AND ABOVE: the visible part alone, straight from the picture.
    const QRectF source((visible.left() - target.left()) / perPixel, (visible.top() - target.top()) / perPixel,
                        visible.width() / perPixel, visible.height() / perPixel);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, zoom < kPixelZoom && std::abs(zoom - 1.0) > 1.0e-4);
    painter.drawImage(visible, m_image, source);
}

void RenderImageView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (!m_image.isNull() && m_fitted) {
        announce(); // (the fitted picture's zoom follows the view's size)
    }
}

void RenderImageView::wheelEvent(QWheelEvent* event) {
    if (m_image.isNull() || event->angleDelta().y() == 0) {
        event->ignore();
        return;
    }
    // (A notch is 120; a touchpad sends fractions of one, which are fractions of a step.)
    const double steps = event->angleDelta().y() / 120.0;
    zoomTo(scale() * std::pow(kZoomStep, steps), event->position());
    event->accept();
}

void RenderImageView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && !m_image.isNull() && !m_fitted) {
        m_panning = true;
        m_panFrom = event->position();
        m_panCentre = m_centre;
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void RenderImageView::mouseMoveEvent(QMouseEvent* event) {
    if (m_panning) {
        // (The picture goes with the pointer: its centre the other way.)
        m_centre = m_panCentre - (event->position() - m_panFrom) * devicePixelRatioF() / m_scale;
        clampCentre();
        update();
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void RenderImageView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && m_panning) {
        m_panning = false;
        setCursor(Qt::OpenHandCursor);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void RenderImageView::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || m_image.isNull()) {
        QWidget::mouseDoubleClickEvent(event);
        return;
    }
    // Between the fitted picture and actual size — at the place that was clicked.
    m_panning = false;
    if (m_fitted) {
        if (std::abs(fitScale() - 1.0) >= 1.0e-4) {
            const QPointF under = (event->position() - origin()) * devicePixelRatioF() / scale();
            m_fitted = false;
            m_scale = 1.0;
            m_centre = under;
            clampCentre();
            announce();
        }
    } else {
        zoomToFit();
    }
    event->accept();
}

} // namespace pose
