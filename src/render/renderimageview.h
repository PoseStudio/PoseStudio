// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderimageview.h
 * @brief The Render window's picture area: the render shown over the window's dark field —
 *        FITTED into the view, or ZOOMED and PANNED to look at it closely.
 *
 * FITTED (the view's state until the user zooms, and again after Zoom to Fit): the picture
 * reduced or enlarged to fill the view with a margin, its proportions kept — a small render reads
 * better filling the view than at 1:1 — and re-fitted as the window is resized.
 *
 * ZOOMED: the mouse wheel zooms about the pointer (a quarter a notch, down to the fitted size —
 * where the view is fitted again — and up to kMostZoom), a drag pans, a double-click goes between
 * the fitted picture and ACTUAL SIZE — one pixel of the picture a pixel of the screen, where a
 * render's grain and an AI Enhance pass's detail are judged. The zoom is kept while the picture
 * is replaced by another OF THE SAME SIZE (a render refining, Compare held, the AI Enhance pass's
 * picture arriving: the same place of each is looked at); a picture of another size is fitted.
 *
 * HOW IT IS DRAWN. Reduced (the usual case: a 4K render in a window), the picture is scaled ONCE
 * with a proper area filter and the result kept until the picture or the zoom changes — the
 * painter's own smooth transform is bilinear, which reduced fourfold leaves fine detail (hair,
 * lashes, a line drawing) sparkling, and it would be redone at every repaint. At actual size and
 * above the visible part alone is drawn, straight from the picture; from kPixelZoom up without
 * smoothing, so the pixels are seen as they are. A transparent picture stands on a checkerboard
 * (a tiled brush, clipped to the picture).
 *
 * The view knows nothing of renders: the Render window hands it pictures (setImage) and a line
 * for when there is none (setHint), and reads zoomPercent() for its status line.
 */

#ifndef RENDERIMAGEVIEW_H
#define RENDERIMAGEVIEW_H

#include <QImage>
#include <QPixmap>
#include <QPointF>
#include <QString>
#include <QWidget>

namespace pose {

class RenderImageView : public QWidget {
    Q_OBJECT

public:
    /// The closest zoom: this many screen pixels a picture pixel.
    static constexpr double kMostZoom = 32.0;
    /// From this zoom up the picture is drawn without smoothing (its pixels as squares).
    static constexpr double kPixelZoom = 4.0;

    explicit RenderImageView(QWidget* parent = nullptr);

    /// The picture to show (null: none, the hint is shown). @p transparent: its background is
    /// transparent (its alpha is coverage) — the checkerboard is drawn under it. (The picture's
    /// FORMAT cannot say: it always has an alpha channel, opaque for an ordinary render.)
    void setImage(const QImage& image, bool transparent = false);
    /// What the view says while it has no picture.
    void setHint(const QString& hint);

    bool hasImage() const { return !m_image.isNull(); }
    /// Whether the picture is fitted to the view (not zoomed by the user).
    bool fitted() const { return m_fitted; }
    /// The zoom as a percentage: screen pixels per picture pixel × 100 (the fitted picture's own
    /// while fitted; 0 without a picture).
    int zoomPercent() const;

public slots:
    /// The picture fitted to the view again.
    void zoomToFit();
    /// ACTUAL SIZE: one pixel of the picture a pixel of the screen, about the view's middle.
    void zoomActual();
    /// @p steps notches closer (above 0) or further (below), about the view's middle — the wheel's
    /// step from the keyboard, and a script's.
    void zoomStep(int steps);

signals:
    /// The zoom changed (the status line's readout), also by a resize while fitted.
    void zoomChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    /// The scale that fits the picture into the view with its margin (screen pixels a picture pixel).
    double fitScale() const;
    /// The scale the picture is drawn at now.
    double scale() const { return m_fitted ? fitScale() : m_scale; }
    /// Zooms to @p scale keeping the picture point under @p anchor (widget coordinates) where it
    /// is; at or under the fitted scale the view is fitted again.
    void zoomTo(double scale, const QPointF& anchor);
    /// The picture's top-left corner in widget coordinates, at the scale and pan as they stand.
    QPointF origin() const;
    /// Keeps the pan within the picture: no more of the field than half the view beside it.
    void clampCentre();
    /// The zoom announced: the test hook's value, the cursor, a repaint, zoomChanged().
    void announce();

    QImage  m_image;
    QSize   m_pictureSize;  // the size of the last picture shown (kept across "no picture")
    bool    m_transparent = false;
    QString m_hint;

    bool    m_fitted = true;
    double  m_scale = 1.0;  // screen (device) pixels a picture pixel, while not fitted
    QPointF m_centre;       // the picture point at the view's middle, while not fitted

    // The reduced picture, kept (see HOW IT IS DRAWN): made for m_image's cacheKey at m_cacheSize.
    QPixmap m_cache;
    qint64  m_cacheKey = 0;
    QSize   m_cacheSize;

    bool    m_panning = false;
    QPointF m_panFrom;      // the pointer where the pan began, and the centre then
    QPointF m_panCentre;
};

} // namespace pose

#endif // RENDERIMAGEVIEW_H
