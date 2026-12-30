// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file factoryresetpreferencespanel.cpp
 * @brief Implements the inline "Factory Reset" preferences page.
 */

#include "factoryresetpreferencespanel.h"

#include <QVBoxLayout>
#include <QLineEdit>
#include <QPushButton>

FactoryResetPreferencesPanel::FactoryResetPreferencesPanel(QWidget* parent)
    : PreferencesPanel(tr("Factory Reset"), parent) {

    // What is reset is what PoseStudio REMEMBERS (its database): the list of asset folders, the
    // favorites and their folders, the preferences. Nothing on disk is touched — the page used to
    // say it "permanently deletes all your asset libraries", which a user reads as their files.
    addDescription(
        tr("Resets PoseStudio to its first-launch state: the list of asset folders, your favorites "
           "and their folders, and every preference are forgotten. Nothing on disk is deleted — your "
           "library folders and files stay where they are. This cannot be undone. PoseStudio restarts "
           "when the reset is complete."));

    addDescription(tr("To confirm, type RESET into the box below, then click \"Factory Reset\"."));

    auto* confirmInput = new QLineEdit(this);
    confirmInput->setObjectName(QStringLiteral("FactoryResetConfirmInput"));
    confirmInput->setPlaceholderText(tr("Type RESET to confirm"));
    confirmInput->setMaximumWidth(240);
    contentLayout()->addWidget(confirmInput);

    auto* resetButton = new QPushButton(tr("Factory Reset"), this);
    resetButton->setObjectName(QStringLiteral("FactoryResetButton"));
    resetButton->setEnabled(false);
    contentLayout()->addWidget(resetButton, 0, Qt::AlignLeft);

    // Enable the reset only once the user has typed the confirmation word (case-insensitive).
    connect(confirmInput, &QLineEdit::textChanged, this, [resetButton](const QString& text) {
        resetButton->setEnabled(text.trimmed().compare(QLatin1String("reset"), Qt::CaseInsensitive) == 0);
    });

    // The page only ASKS: the reset itself — the unsaved-changes prompt first, then the wipe and
    // the restart — is the shell's (DocumentActions::factoryReset), which owns the document and
    // the one way the application relaunches itself.
    connect(resetButton, &QPushButton::clicked, this, &FactoryResetPreferencesPanel::factoryResetRequested);
}
