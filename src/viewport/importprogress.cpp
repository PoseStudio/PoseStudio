// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file importprogress.cpp
 * @brief An import's progress dialog and phase clock. See importprogress.h.
 */

#include "importprogress.h"

#include "errorreporter.h" // an import that failed is reported (diagnostics/)
#include "runmode.h"       // RunMode::scripted (core/): the one test of "nobody is there to dismiss a box"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QProgressDialog>
#include <QWidget>

namespace pose {

ImportProgress::ImportProgress(bool show, const QString& windowTitle, const QString& readingLabel) {
    m_clock.start();
    if (!show) {
        return;
    }
    m_dialog = std::make_unique<QProgressDialog>(readingLabel, QString() /*no cancel button*/, 0, 0,
                                                 QApplication::activeWindow());
    m_dialog->setWindowTitle(windowTitle);
    m_dialog->setWindowModality(Qt::ApplicationModal);
    m_dialog->setMinimumDuration(0); // don't wait for the default ~4s estimate before showing
    m_dialog->setValue(0);           // range 0,0 => a busy indicator while the file parses
    // Force it on-screen and paint it NOW, before the parse blocks the GUI thread (see the class
    // comment for why QProgressDialog's own auto-show would come too late).
    m_dialog->show();
    QApplication::processEvents();
}

ImportProgress::~ImportProgress() = default;

void ImportProgress::parsed() {
    m_parseMs = m_clock.elapsed();
    if (m_dialog) {
        m_dialog->setRange(0, kSteps); // switch the busy indicator to a determinate bar
        m_dialog->setValue(++m_step);  // parse complete
    }
}

void ImportProgress::phase(const QString& label) {
    if (m_dialog) {
        m_dialog->setLabelText(label);
        m_dialog->setValue(++m_step);
    }
}

void ImportProgress::done() {
    if (m_dialog) {
        m_dialog->setValue(kSteps); // complete -> dialog closes
    }
}

QWidget* importDialogParent() {
    // Over the window the import was asked from. (The progress dialog that has just closed may
    // have been the active window until this moment, and nothing is active before the event
    // loop turns: the application's main window then.)
    QWidget* parent = QApplication::activeWindow();
    if (parent == nullptr) {
        for (QWidget* candidate : QApplication::topLevelWidgets()) {
            if (candidate->isVisible() && candidate->inherits("QMainWindow")) {
                parent = candidate;
                break;
            }
        }
    }
    return parent;
}

void reportImportFailure(bool interactive, const QString& title, const QString& path, const QString& detail) {
    // To the developers too (with the user's yes: errorreporter.h) — which KIND of file it was and
    // what the reader said of it; the file's name and place are no part of a report.
    ErrorReporter::report(ErrorReporter::Kind::Failure, QStringLiteral("import.") + QFileInfo(path).suffix().toLower(),
                          detail.section(QLatin1Char('\n'), 0, 0), detail);
    if (!interactive || RunMode::scripted()) {
        return;
    }
    QMessageBox::warning(importDialogParent(), title,
                         QObject::tr("Could not import \"%1\".\n\n%2").arg(QDir::toNativeSeparators(path), detail));
}

} // namespace pose
