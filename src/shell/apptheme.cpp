// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file apptheme.cpp
 * @brief Implementation of AppTheme::install — the app's theming, moved out of main.cpp.
 */

#include "apptheme.h"
#include "appproxystyle.h"

#include <QApplication>
#include <QAbstractButton>
#include <QDebug>
#include <QDialog>
#include <QDialogButtonBox>
#include <QAction>
#include <QEvent>
#include <QFile>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QIcon>
#include <QMenu>
#include <QToolTip>
#include <QPainterPath>
#include <QRegion>
#include <QString>
#include <QStringList>
#include <QTextDocument>

namespace {
/**
 * @brief Strips the heavy native drop shadow from every popup menu, application-wide.
 *
 * Rounded menus (the border-radius in _menumanager.qss) are *translucent* popup windows, which Windows
 * gives a heavy native drop shadow. Setting Qt::NoDropShadowWindowHint on each menu removes that shadow
 * while keeping the rounded corners. It's applied on the menu's Polish event — before its native window
 * is created, so the shadow never appears — which covers menu-bar dropdowns, their submenus, context
 * menus, and the viewport's shader menu alike, from one place.
 *
 * Installed on the QApplication, so it sees EVERY event in the process: the cheap type test runs
 * first and the qobject_cast only for the two event types it acts on.
 */
class MenuShadowFilter : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        const QEvent::Type type = event->type();
        if (type != QEvent::Polish && type != QEvent::Resize) {
            return QObject::eventFilter(watched, event);
        }
        auto* menu = qobject_cast<QMenu*>(watched);
        if (!menu) {
            return QObject::eventFilter(watched, event);
        }
        if (type == QEvent::Polish) {
            menu->setWindowFlag(Qt::NoDropShadowWindowHint, true);
            menu->setAttribute(Qt::WA_TranslucentBackground, true);
        } else {
            // NoDropShadowWindowHint leaves a 2-3px opaque black speck at each sharp outer corner (the
            // triangle outside the border-radius won't clear to transparent). Clip the popup to its
            // rounded-rect shape so those specks are cut away — the mask radius matches the 4px QSS
            // border-radius, so it removes only the corner triangles and not the visible border.
            QPainterPath path;
            path.addRoundedRect(QRectF(menu->rect()), 4, 4);
            menu->setMask(QRegion(path.toFillPolygon().toPolygon()));
        }
        return QObject::eventFilter(watched, event);
    }
};

/**
 * @brief Keeps a dialog's buttons as wide as their labels.
 *
 * global.qss gives every dialog button a `min-width` (so "OK" is not a sliver). Qt's style sheet
 * engine applies a declared min-width as the widget's EXPLICIT minimum width, and an explicit
 * minimum replaces the minimum size hint a layout otherwise honours — so a layout may squeeze a
 * button down to that width whatever its label needs. QMessageBox does exactly that: it fixes
 * its own width from the layout's MINIMUM width, and a box with a short message and three
 * custom buttons came out with "Keep Existing Icon" cut off at both ends.
 *
 * When a dialog is shown (its children are polished by then: the style sheet's font is in their
 * size hints) each button of its button boxes is given its size hint's width as its minimum.
 * The filter sees the Show event before the dialog does, so QMessageBox sizes itself — in its
 * show event — with the buttons at their real widths.
 */
class DialogButtonFilter : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() != QEvent::Show) {
            return QObject::eventFilter(watched, event);
        }
        auto* dialog = qobject_cast<QDialog*>(watched);
        if (!dialog) {
            return QObject::eventFilter(watched, event);
        }
        const QList<QDialogButtonBox*> boxes = dialog->findChildren<QDialogButtonBox*>();
        for (const QDialogButtonBox* box : boxes) {
            const QList<QAbstractButton*> buttons = box->buttons();
            for (QAbstractButton* button : buttons) {
                const int wanted = button->sizeHint().width();
                if (wanted > button->minimumWidth()) {
                    button->setMinimumWidth(wanted);
                }
            }
        }
        return QObject::eventFilter(watched, event);
    }
};

/// A word of a tooltip too wide for a line by itself (a folder's path): cut after a path's
/// separators where it can be, by letters where it cannot.
QStringList toolTipPieces(const QString& word, const QFontMetrics& metrics, int maxWidth) {
    if (metrics.horizontalAdvance(word) <= maxWidth) {
        return {word};
    }
    QStringList segments;
    QString segment;
    for (const QChar c : word) {
        segment += c;
        if (c == QLatin1Char('\\') || c == QLatin1Char('/')) {
            segments.append(segment);
            segment.clear();
        }
    }
    if (!segment.isEmpty()) {
        segments.append(segment);
    }
    QStringList pieces;
    QString piece;
    for (const QString& part : std::as_const(segments)) {
        if (!piece.isEmpty() && metrics.horizontalAdvance(piece + part) > maxWidth) {
            pieces.append(piece);
            piece.clear();
        }
        if (metrics.horizontalAdvance(part) <= maxWidth) {
            piece += part;
            continue;
        }
        for (const QChar c : part) { // (a segment wider than a line: by letters)
            if (!piece.isEmpty() && metrics.horizontalAdvance(piece + c) > maxWidth) {
                pieces.append(piece);
                piece.clear();
            }
            piece += c;
        }
    }
    if (!piece.isEmpty()) {
        pieces.append(piece);
    }
    return pieces;
}

/// @p text broken into lines no wider than @p maxWidth at its spaces (its own line breaks kept),
/// or @p text itself where every line fits already.
QString wrapToolTip(const QString& text, const QFontMetrics& metrics, int maxWidth) {
    const QStringList paragraphs = text.split(QLatin1Char('\n'));
    QStringList lines;
    bool changed = false;
    for (const QString& paragraph : paragraphs) {
        if (metrics.horizontalAdvance(paragraph) <= maxWidth) {
            lines.append(paragraph);
            continue;
        }
        changed = true;
        QString line;
        const QStringList words = paragraph.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        for (const QString& word : words) {
            const QStringList pieces = toolTipPieces(word, metrics, maxWidth);
            for (qsizetype i = 0; i < pieces.size(); ++i) {
                // (The first piece of a word follows a space; the rest of a cut word do not.)
                const QString joined = line.isEmpty() ? pieces[i] : line + (i == 0 ? QStringLiteral(" ") : QString()) + pieces[i];
                if (!line.isEmpty() && metrics.horizontalAdvance(joined) > maxWidth) {
                    lines.append(line);
                    line = pieces[i];
                } else {
                    line = joined;
                }
            }
        }
        lines.append(line);
    }
    return changed ? lines.join(QLatin1Char('\n')) : text;
}

/**
 * @brief Wraps a long tooltip into lines, application-wide.
 *
 * Qt lays a PLAIN-TEXT tooltip out on as many lines as its own line breaks make, however wide
 * that is: a paragraph of advice became one line the width of the screen (the Render window's
 * LoRA slots, 2026-12-14). Rich text it would wrap, but at a width of its own (QTextDocument's
 * idealWidth after adjustSize: an aspect ratio, which makes a one-line tooltip a narrow column).
 * So a plain tooltip with a line wider than kToolTipMaxWidth is shown broken at its spaces into
 * lines that fit; a tooltip that fits is shown as it is, and a rich-text one is left to Qt.
 *
 * Read off the ToolTip event, before the widget sees it: the widget's own tooltip, or a menu's
 * entry's (a menu that shows its entries' tooltips: the pickers' lists, Open Recent). Nothing is
 * changed on the widget: toolTip() still says what it was given.
 */
class ToolTipWrapFilter : public QObject {
public:
    using QObject::QObject;

    /// The widest a tooltip's line is, in pixels.
    static constexpr int kToolTipMaxWidth = 440;
    /// The tooltip's font size: global.qss's `QToolTip { font-size: 13px }` (change them together).
    static constexpr int kToolTipFontPx = 13;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() != QEvent::ToolTip) {
            return QObject::eventFilter(watched, event);
        }
        auto* widget = qobject_cast<QWidget*>(watched);
        if (widget == nullptr) {
            return QObject::eventFilter(watched, event);
        }
        const auto* help = static_cast<QHelpEvent*>(event);
        QString tip;
        QRect area;
        if (auto* menu = qobject_cast<QMenu*>(widget)) {
            QAction* action = menu->toolTipsVisible() ? menu->actionAt(help->pos()) : nullptr;
            if (action == nullptr) {
                return QObject::eventFilter(watched, event);
            }
            // (An entry with no tooltip of its own reads its text as one; the menu shows none.)
            QString text = action->text();
            text.remove(QLatin1Char('&'));
            if (action->toolTip() == text) {
                return QObject::eventFilter(watched, event);
            }
            tip = action->toolTip();
            area = menu->actionGeometry(action);
        } else {
            tip = widget->toolTip();
        }
        if (tip.isEmpty() || Qt::mightBeRichText(tip)) {
            return QObject::eventFilter(watched, event);
        }
        QFont font = QToolTip::font();
        font.setPixelSize(kToolTipFontPx);
        const QString wrapped = wrapToolTip(tip, QFontMetrics(font), kToolTipMaxWidth);
        if (wrapped == tip) {
            return QObject::eventFilter(watched, event); // (it fits: the widget shows it itself)
        }
        QToolTip::showText(help->globalPos(), wrapped, widget, area, widget->toolTipDuration());
        return true;
    }
};

/**
 * @brief Concatenates the app's QSS modules into one stylesheet, in cascade order
 *        (later files can override rules from earlier ones).
 */
QString loadStylesheets() {
    QString combinedStyles;

    const QStringList filesToLoad = {
        QStringLiteral(":/resources/styles/global.qss"),
        QStringLiteral(":/resources/styles/_assetmanager.qss"),
        QStringLiteral(":/resources/styles/_menumanager.qss"),
        QStringLiteral(":/resources/styles/_preferences.qss"),
        QStringLiteral(":/resources/styles/_environment.qss"),
        QStringLiteral(":/resources/styles/_help.qss"),
        QStringLiteral(":/resources/styles/_render.qss"),
        QStringLiteral(":/resources/styles/_scene.qss")
    };

    for (const QString& filePath : filesToLoad) {
        QFile file(filePath);
        if (file.open(QFile::ReadOnly | QFile::Text)) {
            combinedStyles.append(file.readAll()).append(QLatin1Char('\n'));
        } else {
            qWarning() << "[!] Failed to load stylesheet module:" << filePath;
        }
    }
    return combinedStyles;
}
} // namespace

void AppTheme::install(QApplication& app) {
    app.setWindowIcon(QIcon(QStringLiteral(":/resources/icon.png")));

    // Disable the OS-level slide/fade animations for all tooltips (the asset grid uses a
    // custom interactive tooltip and expects instant show/hide).
    QApplication::setEffectEnabled(Qt::UI_AnimateTooltip, false);
    QApplication::setEffectEnabled(Qt::UI_FadeTooltip, false);

    // AppProxyStyle layered over Fusion: forces the custom dark theme to render identically on
    // every platform (never the native OS style), and adds app-wide tweaks (tooltip delays,
    // submenu overlap, dimmed disabled icons). The proxy takes ownership of the Fusion base.
    // "Fusion" must be passed explicitly — a bare AppProxyStyle() would wrap the platform
    // DEFAULT style instead, silently defeating the point.
    app.setStyle(new AppProxyStyle(QStringLiteral("Fusion")));
    app.setStyleSheet(loadStylesheets());

    // Strip the native drop shadow from every popup menu app-wide, keeping their rounded corners
    // (see MenuShadowFilter). Parented to the app so it lives for the whole session.
    app.installEventFilter(new MenuShadowFilter(&app));
    // … and keep every dialog's buttons as wide as their labels (see DialogButtonFilter).
    app.installEventFilter(new DialogButtonFilter(&app));
    // … and break a long tooltip into lines that fit (see ToolTipWrapFilter;
    // POSESTUDIO_TOOLTIP_UNWRAPPED=1 is the A/B: every tooltip as Qt lays it out).
    if (!qEnvironmentVariableIsSet("POSESTUDIO_TOOLTIP_UNWRAPPED")) {
        app.installEventFilter(new ToolTipWrapFilter(&app));
    }
}
