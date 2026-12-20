// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file resourcegraph.cpp
 * @brief One graph of the Performance tab, painted. See resourcegraph.h.
 */

#include "resourcegraph.h"

#include <QFontMetrics>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace pose {

namespace {

// The graph's own colours: the app's dark surfaces (a field a shade under the tab's pane, the
// hairlines' greys) and its muted text.
const QColor kTitleColor(0xd0, 0xd1, 0xd4);
const QColor kAxisColor(0x8b, 0x8d, 0x91);
const QColor kFieldColor(0x1b, 0x1c, 0x1d);
const QColor kGridColor(0x2c, 0x2d, 0x30);
const QColor kBorderColor(0x3a, 0x3b, 0x3e);
const QColor kMarkerColor(0x9a, 0x9c, 0xa0, 150);

constexpr int    kTextPx = 12;      // the header's text
constexpr int    kSmallTextPx = 10; // the scale's and the marks' words
constexpr int    kHeaderGap = 4;    // between the header and the field
constexpr int    kFieldHeight = 58;
constexpr int    kFootGap = 2;      // between the field and the line under it
constexpr int    kReadingGap = 12;  // between two figures of the line under the field
constexpr int    kLabelBackAlpha = 205; // the field's colour behind a word drawn over the lines
constexpr double kLineWidth = 1.6;
constexpr int    kFillAlpha = 46;
constexpr double kInset = 3.0;      // the lines keep this far from the field's top and bottom edge

} // namespace

ResourceGraph::ResourceGraph(const QString& title, QWidget* parent) : QWidget(parent), m_title(title) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setProperty("testValue", 0); // (a script's reading: how many points it draws)
}

void ResourceGraph::setData(const QVector<Line>& lines, double from, double to, double top, const QString& topText,
                            const QString& spanText, const QVector<Marker>& markers, double breakSeconds) {
    m_lines = lines;
    m_from = from;
    m_to = to > from ? to : from + 1.0;
    m_top = top > 0.0 ? top : 1.0;
    m_topText = topText;
    m_spanText = spanText;
    m_markers = markers;
    m_breakSeconds = breakSeconds;
    m_unavailable.clear();
    setProperty("testValue", pointCount());
    update();
}

void ResourceGraph::setUnavailable(const QString& why) {
    m_unavailable = why;
    m_lines.clear();
    m_markers.clear();
    setProperty("testValue", 0);
    update();
}

int ResourceGraph::pointCount() const {
    if (m_lines.isEmpty()) {
        return 0;
    }
    int count = 0;
    for (const QPointF& point : m_lines.front().points) {
        count += std::isfinite(point.y()) ? 1 : 0;
    }
    return count;
}

QSize ResourceGraph::sizeHint() const {
    QFont text = font();
    text.setPixelSize(kTextPx);
    QFont small = text;
    small.setPixelSize(kSmallTextPx);
    return QSize(260, QFontMetrics(text).height() + kHeaderGap + kFieldHeight + kFootGap + QFontMetrics(small).height());
}

QSize ResourceGraph::minimumSizeHint() const {
    return QSize(120, sizeHint().height());
}

void ResourceGraph::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QFont text = font();
    text.setPixelSize(kTextPx);
    QFont small = text;
    small.setPixelSize(kSmallTextPx);
    const QFontMetrics metrics(text);
    const QFontMetrics smallMetrics(small);
    const int          headerHeight = metrics.height();
    const int          footHeight = smallMetrics.height();
    const QRectF       field(0.5, headerHeight + kHeaderGap + 0.5, width() - 1.0,
                             height() - headerHeight - kHeaderGap - kFootGap - footHeight - 1.0);
    const QRect        foot(0, height() - footHeight, width(), footHeight);

    // THE HEADER: the title, and at the right the first line's figure (the whole computer's, or
    // the whole card's) in its colour.
    painter.setFont(text);
    int right = width();
    if (!m_lines.isEmpty() && !m_lines.front().reading.isEmpty() && m_unavailable.isEmpty()) {
        const Line& whole = m_lines.front();
        const int   advance = metrics.horizontalAdvance(whole.reading);
        right -= advance;
        painter.setPen(whole.color);
        painter.drawText(QRect(right, 0, advance, headerHeight), Qt::AlignLeft | Qt::AlignVCenter, whole.reading);
        right -= kReadingGap;
    }
    painter.setPen(kTitleColor);
    painter.drawText(QRect(0, 0, qMax(0, right), headerHeight), Qt::AlignLeft | Qt::AlignVCenter,
                     metrics.elidedText(m_title, Qt::ElideRight, qMax(0, right)));

    // THE FIELD, and the scale's quarter lines.
    painter.setPen(Qt::NoPen);
    painter.setBrush(kFieldColor);
    painter.drawRoundedRect(field, 4, 4);
    painter.setPen(QPen(kGridColor, 1));
    for (int quarter = 1; quarter <= 3; ++quarter) {
        const double y = std::round(field.top() + field.height() * quarter / 4.0) + 0.5;
        painter.drawLine(QPointF(field.left() + 1, y), QPointF(field.right() - 1, y));
    }

    if (!m_unavailable.isEmpty()) {
        painter.setFont(small);
        painter.setPen(kAxisColor);
        painter.drawText(field, Qt::AlignCenter, m_unavailable);
    } else {
        painter.save();
        painter.setClipRect(field.adjusted(1, 1, -1, -1));
        const double span = m_to - m_from;
        const auto   xOf = [&](double seconds) { return field.left() + (seconds - m_from) / span * field.width(); };
        const auto   yOf = [&](double value) {
            const double share = std::clamp(value / m_top, 0.0, 1.0);
            return field.bottom() - kInset - share * (field.height() - 2.0 * kInset);
        };

        // The marked moments, under the lines (their words after the lines, over them).
        m_markerWords.clear();
        painter.setFont(small);
        // (The newest first: where two marks' words would lie over each other, the older one
        // keeps its line and gives up its word.)
        for (qsizetype m = m_markers.size() - 1; m >= 0; --m) {
            const Marker& marker = m_markers[m];
            if (marker.seconds < m_from || marker.seconds > m_to) {
                continue;
            }
            const double x = std::round(xOf(marker.seconds)) + 0.5;
            painter.setPen(QPen(kMarkerColor, 1, Qt::DashLine));
            painter.drawLine(QPointF(x, field.top() + 1), QPointF(x, field.bottom() - 1));
            const int advance = smallMetrics.horizontalAdvance(marker.text);
            // (The word beside its line: to its right, or to its left where the field ends.)
            const double at = x + 4 + advance <= field.right() - 2 ? x + 4 : x - 4 - advance;
            // (On the second line from the top: the first holds the scale's figure.)
            const QRectF where(at - 2, field.top() + 3 + smallMetrics.height(), advance + 4, smallMetrics.height());
            const bool   room = std::none_of(m_markerWords.begin(), m_markerWords.end(), [&where](const MarkerWord& word) {
                return word.where.adjusted(-3, 0, 3, 0).intersects(where);
            });
            if (room) {
                m_markerWords.push_back({where, marker.text});
            }
        }

        // The lines: each a run of points, broken where a reading is missing or a gap lies.
        for (const Line& line : m_lines) {
            QVector<QVector<QPointF>> runs;
            QVector<QPointF>          run;
            double                    last = 0.0;
            for (const QPointF& point : line.points) {
                const bool number = std::isfinite(point.y());
                if (!number || (!run.isEmpty() && point.x() - last > m_breakSeconds)) {
                    if (!run.isEmpty()) {
                        runs.push_back(run);
                        run.clear();
                    }
                }
                if (number) {
                    run.push_back(QPointF(xOf(point.x()), yOf(point.y())));
                    last = point.x();
                }
            }
            if (!run.isEmpty()) {
                runs.push_back(run);
            }
            for (const QVector<QPointF>& points : runs) {
                if (points.size() == 1) {
                    painter.setPen(Qt::NoPen);
                    painter.setBrush(line.color);
                    painter.drawEllipse(points.front(), 1.6, 1.6);
                    continue;
                }
                QPainterPath path(points.front());
                for (qsizetype i = 1; i < points.size(); ++i) {
                    path.lineTo(points[i]);
                }
                if (line.filled) {
                    QPainterPath area = path;
                    area.lineTo(points.back().x(), field.bottom());
                    area.lineTo(points.front().x(), field.bottom());
                    area.closeSubpath();
                    QColor tint = line.color;
                    tint.setAlpha(kFillAlpha);
                    painter.fillPath(area, tint);
                }
                painter.setBrush(Qt::NoBrush);
                painter.setPen(QPen(line.color, kLineWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter.drawPath(path);
            }
        }
        // The marks' words, each on the field's own colour.
        painter.setFont(small);
        for (const MarkerWord& word : m_markerWords) {
            QColor veil = kFieldColor;
            veil.setAlpha(kLabelBackAlpha);
            painter.fillRect(word.where, veil);
            painter.setPen(kMarkerColor);
            painter.drawText(word.where, Qt::AlignCenter, word.text);
        }
        painter.restore();

        // The scale's top figure, in the field's corner over the lines (on the field's own
        // colour, so that a line running along the top does not strike it through).
        painter.setFont(small);
        if (!m_topText.isEmpty()) {
            const QRectF back(field.left() + 3, field.top() + 2, smallMetrics.horizontalAdvance(m_topText) + 6, smallMetrics.height());
            QColor       veil = kFieldColor;
            veil.setAlpha(kLabelBackAlpha);
            painter.fillRect(back, veil);
            painter.setPen(kAxisColor);
            painter.drawText(back, Qt::AlignCenter, m_topText);
        }

        // UNDER THE FIELD: the time's length at the left, "now" at the right, and between them
        // the other lines' figures (PoseStudio's, the AI helper's), each in its line's colour.
        painter.setPen(kAxisColor);
        painter.drawText(foot, Qt::AlignLeft | Qt::AlignVCenter, m_spanText);
        const QString now = tr("now");
        painter.drawText(foot, Qt::AlignRight | Qt::AlignVCenter, now);
        int parts = 0;
        for (qsizetype i = 1; i < m_lines.size(); ++i) {
            if (!m_lines[i].reading.isEmpty()) {
                parts += smallMetrics.horizontalAdvance(m_lines[i].reading) + (parts > 0 ? kReadingGap : 0);
            }
        }
        const int leftEdge = smallMetrics.horizontalAdvance(m_spanText) + kReadingGap;
        const int rightEdge = width() - smallMetrics.horizontalAdvance(now) - kReadingGap;
        if (parts > 0 && parts <= rightEdge - leftEdge) {
            int x = leftEdge + (rightEdge - leftEdge - parts) / 2;
            for (qsizetype i = 1; i < m_lines.size(); ++i) {
                const Line& line = m_lines[i];
                if (line.reading.isEmpty()) {
                    continue;
                }
                const int advance = smallMetrics.horizontalAdvance(line.reading);
                painter.setPen(line.color);
                painter.drawText(QRect(x, foot.top(), advance, foot.height()), Qt::AlignLeft | Qt::AlignVCenter, line.reading);
                x += advance + kReadingGap;
            }
        }
    }

    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(kBorderColor, 1));
    painter.drawRoundedRect(field, 4, 4);
}

} // namespace pose
