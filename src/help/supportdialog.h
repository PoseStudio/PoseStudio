// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file supportdialog.h
 * @brief Help → Support: links to the project's support channels and the built-in manual.
 */

#ifndef SUPPORTDIALOG_H
#define SUPPORTDIALOG_H

#include <QDialog>

class SupportDialog final : public QDialog {
    Q_OBJECT

public:
    /// Open with QDialog::open(). The dialog deletes itself when closed.
    explicit SupportDialog(QWidget *owner);
};

#endif // SUPPORTDIALOG_H
