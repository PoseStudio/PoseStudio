// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file gradientbar.h
 * @brief A TWO-STOP GRADIENT EDITOR: the gradient drawn as a bar, with a handle for each color's
 *        stop — drag a handle to move its stop, click it to choose its color (the owner opens the
 *        color dialog: stopClicked). The Environment tab's color backdrop.
 *
 * The bar shows the gradient as the backdrop draws it — the two DISPLAY colors blended in display
 * values between the stops, color 1 before its stop and color 2 beyond its (stops that cross blend
 * the other way; stops that meet make a hard edge: scene/backdropimage.h's ColorFill). The stops
 * are percent, 0 at the bar's left end and 100 at its right. A drag lands on whole percent, with
 * Shift on tenths (the app's fine scrub, as a DragNumberBox's). Paints itself (no style sheet):
 * the field's grey border, each handle a rounded tab filled with its color, ringed in the accent
 * blue when the pointer is on it.
 *
 * Signals: dragStarted / stopsChanged (every step) / dragFinished bracket a drag — one undo entry
 * for the owner — and setStops is silent. For a scripted test (no desktop input): the slots
 * moveStartTo / moveEndTo are a whole drag of a handle to a place.
 */

#ifndef GRADIENTBAR_H
#define GRADIENTBAR_H

#include <QColor>
#include <QWidget>

namespace pose {

class GradientBar : public QWidget {
    Q_OBJECT
public:
    explicit GradientBar(QWidget* parent = nullptr);

    /// The two colors, as the screen shows them (display sRGB).
    void setColors(const QColor& first, const QColor& second);
    /// The two stops in percent (silent: no signal).
    void   setStops(double start, double end);
    double start() const { return m_stop[0]; }
    double end() const { return m_stop[1]; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

public slots:
    /// A whole drag of a handle to @p percent, as the mouse makes one (the scripted test's door).
    void moveStartTo(int percent);
    void moveEndTo(int percent);

signals:
    void dragStarted();
    /// Each step of a drag: the stops as they now stand.
    void stopsChanged(double start, double end);
    void dragFinished();
    /// A handle pressed and let go without a drag: 0 = color 1's, 1 = color 2's.
    void stopClicked(int stop);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    QRectF barRect() const;
    double xOf(double percent) const;
    double percentAt(double x, bool fine) const;
    int    handleAt(double x) const; ///< the handle under @p x (-1: none)
    void   moveStop(int stop, double percent);

    QColor m_color[2] = {QColor(160, 160, 160), QColor(48, 48, 48)};
    double m_stop[2] = {0.0, 100.0};
    int    m_hover = -1;   ///< the handle the pointer is on
    int    m_pressed = -1; ///< the handle a press took
    bool   m_dragging = false;
    double m_pressX = 0.0;
};

} // namespace pose

#endif // GRADIENTBAR_H
