// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file resourcegraph.h
 * @brief ONE GRAPH of the Performance tab: a title, what the lines read now, and up to a few lines
 *        over time in a field — drawn here with QPainter (no chart library: Qt's own chart
 *        modules are GPL-only, which the project's licensing keeps out).
 *
 * The graph knows nothing of what it shows: its owner (monitorpanel.cpp) hands it the points of
 * each line — x in seconds on the readings' clock, y in the graph's unit, a y that is not a number
 * (NaN) where there was no reading — the range, and the texts. A LINE BREAKS where a point is
 * missing and where two readings lie further apart than the break (the time the sampler was
 * stopped): a gap is shown as a gap, never bridged.
 *
 * The header reads: the title on the left, and on the right one coloured figure a line — the
 * legend and the readout in one ("41 %   PoseStudio 12 %   AI helper 3 %").
 *
 * Drawn on the processor (a QWidget's painter): the Monitor does no work on a graphics card.
 */

#ifndef POSESTUDIO_RESOURCEGRAPH_H
#define POSESTUDIO_RESOURCEGRAPH_H

#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>
#include <QWidget>

namespace pose {

class ResourceGraph : public QWidget {
    Q_OBJECT

public:
    /// One line: its colour, the figure it reads now (the header's part: "PoseStudio 12 %", empty
    /// for a line with nothing to say now), its points, and whether the area under it is tinted.
    struct Line {
        QColor           color;
        QString          reading;
        QVector<QPointF> points;
        bool             filled = false;
    };
    /// A marked moment: a thin vertical line with a word.
    struct Marker {
        double  seconds = 0;
        QString text;
    };

    explicit ResourceGraph(const QString& title, QWidget* parent = nullptr);

    /// Everything a refresh changes, at once: the lines, the time shown (@p from .. @p to, in
    /// seconds), the top of the scale (@p top, in the lines' unit; the bottom is 0) with the words
    /// for it (@p topText: "100 %", "6.0 GB") and for the time's length (@p spanText: "5 min"),
    /// the marks, and the step past which two readings are a gap (@p breakSeconds).
    void setData(const QVector<Line>& lines, double from, double to, double top, const QString& topText,
                 const QString& spanText, const QVector<Marker>& markers, double breakSeconds);
    /// Nothing to draw, and why ("Not available on this computer"); "" shows the lines again.
    void setUnavailable(const QString& why);

    /// How many points that are numbers the first line holds (a script's reading of the graph).
    int pointCount() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString         m_title;
    QVector<Line>   m_lines;
    QVector<Marker> m_markers;
    double          m_from = 0;
    double          m_to = 1;
    double          m_top = 1;
    double          m_breakSeconds = 2.5;

    /// A mark's word and where it is drawn (found with the marks' lines, drawn over the graph's).
    struct MarkerWord {
        QRectF  where;
        QString text;
    };
    QVector<MarkerWord> m_markerWords;
    QString         m_topText;
    QString         m_spanText;
    QString         m_unavailable;
};

} // namespace pose

#endif // POSESTUDIO_RESOURCEGRAPH_H
