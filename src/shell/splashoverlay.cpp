// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file splashoverlay.cpp
 * @brief Implementation of SplashOverlay. See splashoverlay.h for why it is a top-level tool
 *        window rather than a child overlay.
 */

#include "splashoverlay.h"
#include "constants.h"

#include <QApplication>
#include <QColor>
#include <QEvent>
#include <QGraphicsDropShadowEffect>
#include <QLabel>
#include <QMouseEvent>
#include <QPixmap>
#include <QPoint>
#include <QRect>
#include <QShowEvent>
#include <QVBoxLayout>
#include <QWindow>

SplashOverlay::SplashOverlay(QWidget *parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint) {
    // Qt::Tool (the window *type*, not just the hints) is what actually promotes this
    // parented widget into a top-level window — without it the hints are ignored and it
    // stays a child widget hidden behind the native viewport. Tool, not Qt::Window: the splash
    // belongs to the main window, and a full application window type would show up as a
    // SECOND taskbar entry on X11/Wayland, where the WM also stacks it wherever it pleases
    // (the splash could end up BEHIND the main window and linger until clicked). A tool window
    // is kept out of the window list and associated with its parent. Note: deliberately NO
    // Qt::WindowStaysOnTopHint — as an owned window it already sits above its parent's
    // viewport, and a global topmost hint would also block every *other* application.
    setAttribute(Qt::WA_StyledBackground, true);
    setAttribute(Qt::WA_TranslucentBackground, true); // see-through except the artwork
    setStyleSheet("background-color: rgba(0, 0, 0, 0);");

    QVBoxLayout *layout = new QVBoxLayout(this);
    QLabel *imageLabel = new QLabel(this);

    constexpr int targetWidth = 740;
    constexpr int targetHeight = 555;

    // Downscale from the source resolution here (once) rather than letting Qt
    // stretch the raw pixmap at paint time, which would look blurry.
    QPixmap originalPixmap(":/resources/splash_screen_02.png");
    QPixmap scaledPixmap = originalPixmap.scaled(
        targetWidth, targetHeight, Qt::KeepAspectRatio, Qt::SmoothTransformation);

    imageLabel->setPixmap(scaledPixmap);
    imageLabel->setAlignment(Qt::AlignCenter);
    imageLabel->setStyleSheet("background-color: transparent;");
    // Fixed-size + centered (rather than letting the layout stretch it) so the pixmap's
    // top-left corner is always at a known offset within imageLabel — required for the
    // version label below to be positioned in the artwork's own coordinate space.
    imageLabel->setFixedSize(scaledPixmap.size());
    layout->addWidget(imageLabel, 0, Qt::AlignCenter);

    // Live version number, overlaid just to the left of "BLUEPRINT" baked into the
    // artwork, so it doesn't need to be re-baked into the image on every release.
    // Coordinates were measured against the splash art's native size (BLUEPRINT spans
    // roughly x:1042-1147, y:90-119 out of 1200x900) and scaled to match here. A new
    // splash picture must keep that size and its text panel where it is (splash_screen_02.png
    // has the first picture's panel pixel for pixel), or these numbers move with it.
    const qreal artScale = scaledPixmap.width() / qreal(originalPixmap.width());
    QLabel *versionLabel = new QLabel(QString::fromLatin1(Constants::APP_VERSION), imageLabel);
    versionLabel->setObjectName("SplashVersionLabel");
    versionLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    // An ID selector, not a bare property list: global.qss's "QLabel { color: #ffffff; ... }"
    // otherwise wins the cascade over an instance-level style that only sets a few properties.
    versionLabel->setStyleSheet(
        "#SplashVersionLabel { background-color: transparent; color: #d6d6d6; font-size: 14px; font-weight: 800; padding: 0; }");
    constexpr int blueprintLeftOrig = 1040;
    constexpr int blueprintCenterYOrig = 110;
    constexpr int versionLabelWidth = 70;
    constexpr int versionLabelHeight = 20;
    constexpr int gapBeforeBlueprint = 6;
    const int blueprintLeftScaled = qRound(blueprintLeftOrig * artScale);
    const int blueprintCenterYScaled = qRound(blueprintCenterYOrig * artScale);
    versionLabel->setGeometry(
        blueprintLeftScaled - gapBeforeBlueprint - versionLabelWidth,
        blueprintCenterYScaled - versionLabelHeight / 2,
        versionLabelWidth, versionLabelHeight);

    // Drop shadow so the splash image lifts off the dark overlay behind it. The overlay
    // itself is near-black, so the shadow needs to be fully opaque and fairly large to
    // read against it at all.
    QGraphicsDropShadowEffect *shadow = new QGraphicsDropShadowEffect(imageLabel);
    shadow->setBlurRadius(24);
    shadow->setOffset(6, 6);
    shadow->setColor(QColor(0, 0, 0, 120));
    imageLabel->setGraphicsEffect(shadow);

    if (parent) {
        syncGeometryToParent();
    }
    // Dismiss on the next mouse press ANYWHERE in the app, not just on the splash window.
    // As a translucent top-level window, clicks on its fully-transparent regions fall
    // through to the app beneath it, so watching only this widget would miss them — filter
    // the whole application instead (see eventFilter for which presses it also consumes).
    // (The parent's resize/move events also arrive through this same app-wide filter, which
    // keeps the overlay aligned over the window.)
    if (qApp) {
        qApp->installEventFilter(this);
    }
}

void SplashOverlay::mousePressEvent(QMouseEvent *) {
    dismiss(Qt::NoButton); // fallback; in practice the app-wide filter intercepts the press first
}

void SplashOverlay::showEvent(QShowEvent *event) {
    // Parent geometry may have shifted between construction and show(); re-align, and
    // make sure we're stacked above the (native) viewport. (The steady-state stacking on
    // Linux comes from the tool window type itself; this re-raise covers the initial show.)
    syncGeometryToParent();
    raise();
    QWidget::showEvent(event);
}

bool SplashOverlay::eventFilter(QObject *watched, QEvent *event) {
    const QEvent::Type type = event->type();
    // As a top-level window we don't move with the parent automatically, so follow both
    // its resizes and moves to stay aligned over the window.
    if (!m_dismissed && watched == parent() && (type == QEvent::Resize || type == QEvent::Move)) {
        syncGeometryToParent();
    }
    // A press or a release is read as it arrives at a WINDOW, before a widget gets its copy: one
    // physical click, one reading.
    if ((type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease) || !watched->isWindowType()) {
        return QWidget::eventFilter(watched, event);
    }
    const Qt::MouseButton button = static_cast<QMouseEvent *>(event)->button();
    if (m_dismissed) {
        // Gone from the screen, and still here for one thing: the release of the press that
        // dismissed it. (Another button's release is not it. A press instead: that release
        // never came, and this press is nobody's but its widget's.)
        if (type == QEvent::MouseButtonRelease && button != m_swallowButton) {
            return false;
        }
        finish();
        return type == QEvent::MouseButtonRelease;
    }
    if (type != QEvent::MouseButtonPress) {
        return QWidget::eventFilter(watched, event);
    }
    // ANY press dismisses the splash. It is CONSUMED — so that the dismissing click does not
    // also act on whatever sits underneath — only where it landed on the splash's own area,
    // and then its release is consumed too: a release with no press before it is not nothing
    // to everyone (the viewport opens its context menu on a right button's release). A press
    // on a window that came up OVER the splash — the update prompt's buttons — is that
    // window's: it dismisses the splash and does what it was pressed for.
    const bool ownArea = onOwnArea(static_cast<QWindow *>(watched));
    dismiss(ownArea ? button : Qt::NoButton);
    return ownArea;
}

bool SplashOverlay::onOwnArea(const QWindow *target) const {
    const QWindow *top = target;
    while (top->parent() != nullptr) {
        top = top->parent(); // a native child (the 3D viewport) counts as the window it is in
    }
    if (top == windowHandle()) {
        return true; // the artwork
    }
    // … and, through the splash's transparent regions, the window it covers or a tool window
    // floating over that one (the viewport's strip): they lie UNDER the splash.
    const QWidget *owner = parentWidget();
    const QWindow *covered = owner != nullptr ? owner->window()->windowHandle() : nullptr;
    return covered != nullptr && (top == covered || (top->type() == Qt::Tool && top->transientParent() == covered));
}

void SplashOverlay::dismiss(Qt::MouseButton awaitedRelease) {
    if (m_dismissed) {
        return;
    }
    m_dismissed = true;
    m_swallowButton = awaitedRelease;
    hide();
    emit dismissed();
    if (awaitedRelease == Qt::NoButton) {
        finish(); // nothing to wait for
    }
}

void SplashOverlay::finish() {
    if (qApp) {
        qApp->removeEventFilter(this);
    }
    deleteLater();
}

void SplashOverlay::syncGeometryToParent() {
    if (QWidget *p = parentWidget()) {
        setGeometry(QRect(p->mapToGlobal(QPoint(0, 0)), p->size()));
    }
}
