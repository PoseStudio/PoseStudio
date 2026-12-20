// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file angledial.h
 * @brief AN ANGLE AS A DIAL: a small circle with a hand pointing the way, set by pressing and
 *        dragging round it — the Environment tab's gradient Angle, beside its number box.
 *
 * The angle is in degrees as CSS gives a gradient's: 0 points UP, 90 to the RIGHT (clockwise on
 * screen), 0 ≤ angle < 360. A press points the hand at the pointer and a drag turns it after the
 * pointer, on whole degrees — with Shift on steps of 15 (the angles a gradient is mostly wanted
 * at). Paints itself in the properties tabs' field colors.
 *
 * Signals: dragStarted / angleChanged (every step) / dragFinished bracket a gesture — one undo
 * entry for the owner — and setAngle is silent. turnTo is a whole gesture, for a scripted test.
 */

#ifndef ANGLEDIAL_H
#define ANGLEDIAL_H

#include <QWidget>

namespace pose {

class AngleDial : public QWidget {
    Q_OBJECT
public:
    explicit AngleDial(QWidget* parent = nullptr);

    /// The angle in degrees (silent: no signal), wrapped into 0..360.
    void   setAngle(double degrees);
    double angle() const { return m_angle; }

    QSize sizeHint() const override;

public slots:
    /// A whole gesture turning the dial to @p degrees, as the mouse makes one.
    void turnTo(int degrees);

signals:
    void dragStarted();
    void angleChanged(double degrees);
    void dragFinished();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void changeEvent(QEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void pointAt(const QPointF& at, bool coarse);

    double m_angle = 0.0;
    bool   m_dragging = false;
    bool   m_hover = false;
};

} // namespace pose

#endif // ANGLEDIAL_H
