// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file devlevers.cpp
 * @brief The shell's picture levers (see devlevers.h): the User Manual, Help → License and the
 *        What's New window, each opened by a timer after startup, saved as a PNG, and the
 *        application quit.
 *
 * The delays are deliberate: the first (1.2 s; 0.8 s for the What's New window) lets the main
 * window come up and the viewport build its renderer, the second (0.6 s) lets the opened window
 * lay out and paint before it is grabbed.
 */

#include "devlevers.h"

#include "helpwindow.h"
#include "licensenotice.h"
#include "whatsnewdialog.h"

#include <QApplication>
#include <QByteArray>
#include <QEvent>
#include <QMainWindow>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <cstdio>

namespace {

/// The window trace's filter (DevLevers::traceWindows): one line per top-level Show / Hide.
class WindowTrace : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        const QEvent::Type type = event->type();
        if ((type == QEvent::Show || type == QEvent::Hide) && watched->isWidgetType()) {
            const auto* widget = static_cast<const QWidget*>(watched);
            if (widget->isWindow()) {
                const QObject* owner = widget->parent();
                std::fprintf(stderr, "[window] %s %s '%s' flags 0x%x %dx%d parent %s '%s'\n", type == QEvent::Show ? "show" : "hide",
                             widget->metaObject()->className(), qPrintable(widget->objectName()),
                             static_cast<unsigned>(widget->windowFlags()), widget->width(), widget->height(),
                             owner ? owner->metaObject()->className() : "(none)", owner ? qPrintable(owner->objectName()) : "");
                std::fflush(stderr);
            }
        }
        return false;
    }
};

} // namespace

void DevLevers::traceWindows() {
    if (qEnvironmentVariableIsSet("POSESTUDIO_WINDOW_TRACE")) {
        qApp->installEventFilter(new WindowTrace(qApp));
    }
}

void DevLevers::arm(QMainWindow& mainWindow) {
    // POSESTUDIO_WHATS_NEW=1 raises the What's New window at once (whatever version is
    // remembered, and without waiting for the boot splash to be dismissed).
    if (qEnvironmentVariableIsSet("POSESTUDIO_WHATS_NEW")) {
        QTimer::singleShot(800, &mainWindow, [&mainWindow]() {
            const QByteArray shotPath = qgetenv("POSESTUDIO_WHATS_NEW_SHOT");
            if (shotPath.isEmpty()) {
                WhatsNewDialog::showIfUpdated(&mainWindow);
            } else {
                // POSESTUDIO_WHATS_NEW_SHOT=<png>: save a picture of the window and exit (the
                // manual shot's twin: how the window is LOOKED at without a desktop). The picture
                // lever makes this a probing run, in which the window never opens of its own
                // accord (and nothing is remembered as seen): it is opened as Help > What's New
                // opens it.
                WhatsNewDialog::showNow(&mainWindow);
                QTimer::singleShot(600, &mainWindow, [shotPath]() {
                    for (QWidget* top : QApplication::topLevelWidgets()) {
                        if (auto* dialog = qobject_cast<WhatsNewDialog*>(top)) {
                            dialog->grab().save(QString::fromUtf8(shotPath));
                        }
                    }
                    QApplication::quit();
                });
            }
        });
    }

    // Developer lever: POSESTUDIO_MANUAL_SHOT=<png> opens the User Manual (at the page named by
    // POSESTUDIO_MANUAL_PAGE, else its first page), saves a picture of the window and exits — the
    // way to LOOK at a manual change without a desktop (the docs/manual/README.md workflow).
    if (const QByteArray shotPath = qgetenv("POSESTUDIO_MANUAL_SHOT"); !shotPath.isEmpty()) {
        const QString page = QString::fromUtf8(qgetenv("POSESTUDIO_MANUAL_PAGE"));
        QTimer::singleShot(1200, &mainWindow, [&mainWindow, page, shotPath]() {
            HelpWindow::open(&mainWindow, page);
            QTimer::singleShot(600, &mainWindow, [shotPath]() {
                for (QWidget* top : QApplication::topLevelWidgets()) {
                    if (auto* help = qobject_cast<HelpWindow*>(top)) {
                        // (POSESTUDIO_MANUAL_SEARCH=<words> exercises the search too)
                        const QString search = QString::fromUtf8(qgetenv("POSESTUDIO_MANUAL_SEARCH"));
                        if (!search.isEmpty()) {
                            help->setSearchText(search);
                        }
                        help->grab().save(QString::fromUtf8(shotPath));
                    }
                }
                QApplication::quit();
            });
        });
    }

    // Developer lever: POSESTUDIO_LICENSE_SHOT=<png> opens Help → License, saves a picture of the
    // box and exits — how the notice is LOOKED at without a desktop.
    if (const QByteArray shotPath = qgetenv("POSESTUDIO_LICENSE_SHOT"); !shotPath.isEmpty()) {
        QTimer::singleShot(1200, &mainWindow, [&mainWindow, shotPath]() {
            LicenseNotice::show(&mainWindow);
            QTimer::singleShot(600, &mainWindow, [&mainWindow, shotPath]() {
                if (auto* box = mainWindow.findChild<QWidget*>(QStringLiteral("LicenseNotice"))) {
                    box->grab().save(QString::fromUtf8(shotPath));
                }
                QApplication::quit();
            });
        });
    }
}
