// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

// The Scene panel's icons, drawn. Each is laid out on a unit square — (0,0) its top left, (1,1)
// its bottom right — and scaled into the rectangle it is given, so one drawing serves every size.

#include "sceneicons.h"

#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace pose::sceneicons {

namespace {

constexpr double kPi = 3.14159265358979323846;

/// Draws on the unit square laid over a rectangle.
class Unit {
public:
    Unit(QPainter& painter, const QRectF& rect, const QColor& color) : m_p(painter), m_color(color) {
        // A square, centered in the rectangle (a row may give a wider one).
        const double side = std::min(rect.width(), rect.height());
        m_origin = QPointF(rect.center().x() - side / 2.0, rect.center().y() - side / 2.0);
        m_side = side;
        m_p.save();
        m_p.setRenderHint(QPainter::Antialiasing, true);
        stroke();
    }
    ~Unit() { m_p.restore(); }
    Unit(const Unit&) = delete;
    Unit& operator=(const Unit&) = delete;

    QPointF at(double x, double y) const { return {m_origin.x() + x * m_side, m_origin.y() + y * m_side}; }
    double  len(double v) const { return v * m_side; }

    /// Outlines from here on (the default), @p width in sixteenths of the square.
    void stroke(double width = 1.3) {
        QPen pen(m_color, m_side / 16.0 * width);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        m_p.setPen(pen);
        m_p.setBrush(Qt::NoBrush);
    }
    /// Filled shapes from here on.
    void fill() {
        m_p.setPen(Qt::NoPen);
        m_p.setBrush(m_color);
    }
    void line(double x0, double y0, double x1, double y1) { m_p.drawLine(at(x0, y0), at(x1, y1)); }
    void circle(double x, double y, double r) { m_p.drawEllipse(at(x, y), len(r), len(r)); }
    void polygon(std::initializer_list<QPointF> unitPoints) {
        QPolygonF shape;
        for (const QPointF& p : unitPoints) {
            shape << at(p.x(), p.y());
        }
        m_p.drawPolygon(shape);
    }
    void path(const QPainterPath& unitPath) {
        QTransform toRect;
        toRect.translate(m_origin.x(), m_origin.y());
        toRect.scale(m_side, m_side);
        m_p.drawPath(toRect.map(unitPath));
    }
    /// Short rays round a point, from @p inner to @p outer of it, @p count of them.
    void rays(double x, double y, double inner, double outer, int count, double turn = 0.0) {
        for (int k = 0; k < count; ++k) {
            const double a = turn + 2.0 * kPi * k / count;
            line(x + inner * std::cos(a), y + inner * std::sin(a), x + outer * std::cos(a), y + outer * std::sin(a));
        }
    }

private:
    QPainter& m_p;
    QColor    m_color;
    QPointF   m_origin;
    double    m_side = 16.0;
};

void drawCollection(Unit& u) {
    // A box seen from the front, its lid a band along the top.
    QPainterPath box;
    box.addRoundedRect(QRectF(0.14, 0.24, 0.72, 0.56), 0.07, 0.07);
    u.path(box);
    u.line(0.14, 0.42, 0.86, 0.42);
    u.line(0.42, 0.33, 0.58, 0.33);
}

void drawFigure(Unit& u) {
    // A person: head, shoulders and body as one filled shape.
    u.fill();
    u.circle(0.5, 0.25, 0.14);
    QPainterPath body;
    body.moveTo(0.22, 0.88);
    body.cubicTo(0.20, 0.56, 0.34, 0.46, 0.50, 0.46);
    body.cubicTo(0.66, 0.46, 0.80, 0.56, 0.78, 0.88);
    body.closeSubpath();
    u.path(body);
}

void drawObject(Unit& u) {
    // A cube, seen from a corner above it.
    u.polygon({{0.5, 0.12}, {0.84, 0.30}, {0.84, 0.68}, {0.5, 0.88}, {0.16, 0.68}, {0.16, 0.30}});
    u.line(0.16, 0.30, 0.5, 0.48);
    u.line(0.84, 0.30, 0.5, 0.48);
    u.line(0.5, 0.48, 0.5, 0.88);
}

void drawSplat(Unit& u) {
    // A cloud of soft dots.
    u.fill();
    const double dots[][3] = {{0.30, 0.30, 0.09}, {0.58, 0.22, 0.07}, {0.74, 0.42, 0.10}, {0.46, 0.50, 0.12},
                              {0.24, 0.64, 0.08}, {0.60, 0.74, 0.09}, {0.82, 0.70, 0.05}, {0.40, 0.82, 0.05}};
    for (const auto& d : dots) {
        u.circle(d[0], d[1], d[2]);
    }
}

void drawHair(Unit& u) {
    // Three strands falling in a wave.
    for (const double x : {0.28, 0.50, 0.72}) {
        QPainterPath strand;
        strand.moveTo(x, 0.14);
        strand.cubicTo(x + 0.14, 0.34, x - 0.14, 0.58, x + 0.04, 0.86);
        u.path(strand);
    }
}

void drawLight(Unit& u, int kind) {
    switch (kind) {
    case 1: { // a spot: the lamp's point, its cone, the pool it lights
        u.line(0.50, 0.14, 0.20, 0.72);
        u.line(0.50, 0.14, 0.80, 0.72);
        QPainterPath pool;
        pool.addEllipse(QRectF(0.20, 0.62, 0.60, 0.22));
        u.path(pool);
        u.fill();
        u.circle(0.50, 0.14, 0.07);
        break;
    }
    case 2: // an area light: the panel, and the light leaving one face
        u.polygon({{0.16, 0.18}, {0.84, 0.18}, {0.84, 0.46}, {0.16, 0.46}});
        u.line(0.28, 0.60, 0.24, 0.84);
        u.line(0.50, 0.60, 0.50, 0.86);
        u.line(0.72, 0.60, 0.76, 0.84);
        break;
    case 3: // a sun: a disc and its rays
        u.circle(0.5, 0.5, 0.17);
        u.rays(0.5, 0.5, 0.28, 0.40, 8);
        break;
    default: { // a point light: a bulb and its cap
        QPainterPath bulb;
        bulb.moveTo(0.40, 0.66);
        bulb.cubicTo(0.40, 0.56, 0.24, 0.52, 0.24, 0.36);
        bulb.cubicTo(0.24, 0.20, 0.36, 0.12, 0.50, 0.12);
        bulb.cubicTo(0.64, 0.12, 0.76, 0.20, 0.76, 0.36);
        bulb.cubicTo(0.76, 0.52, 0.60, 0.56, 0.60, 0.66);
        bulb.closeSubpath();
        u.path(bulb);
        u.line(0.41, 0.76, 0.59, 0.76);
        u.line(0.44, 0.86, 0.56, 0.86);
        break;
    }
    }
}

void drawCamera(Unit& u) {
    // A film camera from the side: the body, and the lens hood opening to the right.
    QPainterPath body;
    body.addRoundedRect(QRectF(0.10, 0.34, 0.52, 0.40), 0.06, 0.06);
    u.path(body);
    u.polygon({{0.62, 0.48}, {0.90, 0.34}, {0.90, 0.74}, {0.62, 0.60}});
    u.fill();
    u.circle(0.26, 0.22, 0.09);
    u.circle(0.48, 0.22, 0.09);
}

void drawBone(Unit& u) {
    // A bone as rigs draw one: a joint, and a long diamond tapering to the next.
    u.polygon({{0.24, 0.76}, {0.30, 0.52}, {0.82, 0.18}, {0.48, 0.70}});
    u.fill();
    u.circle(0.20, 0.80, 0.08);
}

void drawNull(Unit& u) {
    // A null as it stands in the viewport: three axes crossing at a point (one drawn in depth).
    u.line(0.12, 0.56, 0.88, 0.56);
    u.line(0.50, 0.12, 0.50, 0.90);
    u.line(0.26, 0.80, 0.74, 0.32);
}

} // namespace

QColor kindColor(OutlineKind kind) {
    switch (kind) {
    case OutlineKind::Collection: return QColor(0xd6, 0xd8, 0xdb);
    case OutlineKind::Figure: return QColor(0xf0, 0xa2, 0x55);
    case OutlineKind::Object: return QColor(0xe3, 0xb9, 0x7e);
    case OutlineKind::Splat: return QColor(0x7f, 0xcf, 0xbf);
    case OutlineKind::Hair: return QColor(0xc9, 0xa5, 0x82);
    case OutlineKind::Light: return QColor(0xf2, 0xd4, 0x5c);
    case OutlineKind::Camera: return QColor(0x8f, 0xb4, 0xe8);
    case OutlineKind::Bone: return QColor(0x9a, 0xa0, 0xa6);
    case OutlineKind::Null: return QColor(0xb7, 0xa6, 0xe0);
    }
    return QColor(0xd6, 0xd8, 0xdb);
}

void paintKind(QPainter& painter, const QRectF& rect, OutlineKind kind, int detail, const QColor& color) {
    Unit u(painter, rect, color);
    switch (kind) {
    case OutlineKind::Collection: drawCollection(u); break;
    case OutlineKind::Figure: drawFigure(u); break;
    case OutlineKind::Object: drawObject(u); break;
    case OutlineKind::Splat: drawSplat(u); break;
    case OutlineKind::Hair: drawHair(u); break;
    case OutlineKind::Light: drawLight(u, detail); break;
    case OutlineKind::Camera: drawCamera(u); break;
    case OutlineKind::Bone: drawBone(u); break;
    case OutlineKind::Null: drawNull(u); break;
    }
}

void paintEye(QPainter& painter, const QRectF& rect, bool open, const QColor& color) {
    Unit u(painter, rect, color);
    if (open) {
        QPainterPath almond;
        almond.moveTo(0.08, 0.50);
        almond.quadTo(0.50, 0.08, 0.92, 0.50);
        almond.quadTo(0.50, 0.92, 0.08, 0.50);
        u.path(almond);
        u.fill();
        u.circle(0.50, 0.50, 0.13);
    } else {
        QPainterPath lid;
        lid.moveTo(0.08, 0.44);
        lid.quadTo(0.50, 0.84, 0.92, 0.44);
        u.path(lid);
        u.line(0.24, 0.62, 0.17, 0.76);
        u.line(0.50, 0.68, 0.50, 0.84);
        u.line(0.76, 0.62, 0.83, 0.76);
    }
}

void paintRender(QPainter& painter, const QRectF& rect, bool included, const QColor& color) {
    Unit u(painter, rect, color);
    QPainterPath frame;
    frame.addRoundedRect(QRectF(0.10, 0.20, 0.80, 0.60), 0.07, 0.07);
    u.path(frame);
    if (included) {
        // The picture in the frame: a hill and a sun.
        u.fill();
        u.polygon({{0.18, 0.72}, {0.42, 0.44}, {0.58, 0.60}, {0.68, 0.52}, {0.82, 0.72}});
        u.circle(0.70, 0.36, 0.07);
    } else {
        u.line(0.22, 0.70, 0.78, 0.30); // an empty frame, struck through
    }
}

void paintSelect(QPainter& painter, const QRectF& rect, bool selectable, const QColor& color) {
    Unit u(painter, rect, color);
    // A pointer: its tip up and to the left, its tail down and to the right.
    if (selectable) {
        u.fill();
    }
    u.polygon({{0.26, 0.12}, {0.26, 0.76}, {0.42, 0.62}, {0.53, 0.88}, {0.64, 0.83}, {0.53, 0.58}, {0.74, 0.58}});
    if (!selectable) {
        u.line(0.14, 0.86, 0.86, 0.14); // struck through
    }
}

void paintBranchArrow(QPainter& painter, const QRectF& rect, bool open, const QColor& color) {
    Unit u(painter, rect, color);
    u.fill();
    if (open) {
        u.polygon({{0.26, 0.38}, {0.74, 0.38}, {0.50, 0.68}});
    } else {
        u.polygon({{0.38, 0.26}, {0.68, 0.50}, {0.38, 0.74}});
    }
}

} // namespace pose::sceneicons
