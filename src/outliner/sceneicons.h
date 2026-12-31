// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/*
 * The Scene panel's icons, DRAWN (no image files): what kind of thing a row is — a collection, a
 * figure, an object, a Gaussian splat scene, a hair, a light of each kind, a camera, a bone — and
 * its two switches, the eye (shown in the viewport) and the picture (included in a render).
 *
 * Drawn with a painter into whatever rectangle the row gives, so they are sharp at any screen
 * scale and take any color: a row that is hidden is drawn dim, the hovered switch in the accent.
 */

#pragma once

#include "sceneoutline.h" // OutlineKind

#include <QColor>
#include <QRectF>

class QPainter;

namespace pose::sceneicons {

/// The icon of a row's kind in @p rect (a square of about 16 px), in @p color. @p detail is a
/// light's kind (LightKind as a number: point, spot, area, sun), nothing for any other row.
void paintKind(QPainter& painter, const QRectF& rect, OutlineKind kind, int detail, const QColor& color);

/// The color a row's icon is drawn in while the row is shown (each kind its own, so a long list
/// can be read by color as well as by shape).
QColor kindColor(OutlineKind kind);

/// The VIEWPORT switch: an eye, open (shown) or shut (hidden).
void paintEye(QPainter& painter, const QRectF& rect, bool open, const QColor& color);

/// The RENDER switch: a picture frame with a sun and a hill (included), or the empty frame struck
/// through (left out).
void paintRender(QPainter& painter, const QRectF& rect, bool included, const QColor& color);

/// The SELECT switch: a pointer arrow (a click in the viewport selects it), or its outline struck
/// through (a click passes over it).
void paintSelect(QPainter& painter, const QRectF& rect, bool selectable, const QColor& color);

/// The small triangle that opens and closes a row with rows under it.
void paintBranchArrow(QPainter& painter, const QRectF& rect, bool open, const QColor& color);

} // namespace pose::sceneicons
