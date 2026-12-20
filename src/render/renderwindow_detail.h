// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderwindow_detail.h
 * @brief What the Render window's two translation units share and nobody else needs: the busy
 *        pointer, the idle hint, and how a length of time is written. Private to
 *        renderwindow.cpp and renderwindow_status.cpp.
 */

#ifndef RENDERWINDOW_DETAIL_H
#define RENDERWINDOW_DETAIL_H

#include <QApplication>
#include <QCoreApplication>
#include <QString>

namespace pose::renderwindow {

/// The busy pointer for as long as one of these lives: the window is at work on the GUI thread
/// (a capture, an engine being stopped, a picture being drawn, a large file being encoded) and
/// takes no click meanwhile. Restored however the scope is left.
struct BusyPointer {
    BusyPointer() { QApplication::setOverrideCursor(Qt::BusyCursor); }
    ~BusyPointer() { QApplication::restoreOverrideCursor(); }
    BusyPointer(const BusyPointer&) = delete;
    BusyPointer& operator=(const BusyPointer&) = delete;
};

/// What the picture area says while there is nothing to show and nothing rendering.
inline QString idleHint() {
    return QCoreApplication::translate("pose::RenderWindow", "Press Render (F12) to render the scene as the viewport frames it.");
}

/// A length of time as minutes and seconds: "0:07", "12:40".
inline QString minutesSeconds(double seconds) {
    const int total = static_cast<int>(seconds + 0.5);
    return QStringLiteral("%1:%2").arg(total / 60).arg(total % 60, 2, 10, QLatin1Char('0'));
}

} // namespace pose::renderwindow

#endif // RENDERWINDOW_DETAIL_H
