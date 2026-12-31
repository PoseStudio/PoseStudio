// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file preferencesdialog.h
 * @brief Declares the PreferencesDialog popup.
 */

#ifndef PREFERENCESDIALOG_H
#define PREFERENCESDIALOG_H

#include <QDialog>

class QColor;
class QListWidget;
class QStackedWidget;
class PreferencesPanel;

/**
 * @class PreferencesDialog
 * @brief Modal popup for editing user preferences.
 *
 * A vertical tab list down the left drives a stack of panels on the right. Each panel is a
 * PreferencesPanel subclass living in its own file; new tabs are registered through
 * addPanel(), keeping the left nav and right stack in lock-step.
 */
class PreferencesDialog : public QDialog {
    Q_OBJECT

public:
    explicit PreferencesDialog(QWidget* parent = nullptr);

    /// Jumps to the tab whose nav label matches `tabLabel` (e.g. "Assets"). No-op if not found.
    void selectTab(const QString& tabLabel);

signals:
    /// Forwarded from AssetsPreferencesPanel so callers don't need to know which tab owns it.
    void assetLibrariesChanged();

    /// Forwarded from AssetsPreferencesPanel when the user double-clicks a library row.
    /// The dialog closes itself right after, so the caller's navigation is actually visible.
    void navigateToLibraryRequested(const QString& path);

    /// Forwarded from SelectionPreferencesPanel: the selection outline / the joint highlight as
    /// it now stands (its color as shown, its opacity 0..1) — announced on every change, a
    /// color being picked included, so the caller's viewport shows it at once.
    void selectionOutlineChanged(const QColor& color, double opacity);
    void jointHighlightChanged(const QColor& color, double opacity);
    void jointHoverChanged(const QColor& color, double opacity);

    /// Forwarded from FactoryResetPreferencesPanel: the user confirmed a factory reset. The
    /// caller does it (the unsaved-changes prompt, the wipe, the relaunch).
    void factoryResetRequested();

private:
    /// Registers a panel as a tab: adds its label to the left nav and its page to the stack.
    void addPanel(const QString& tabLabel, PreferencesPanel* panel);

    QListWidget* m_nav = nullptr;
    QStackedWidget* m_stack = nullptr;
};

#endif // PREFERENCESDIALOG_H
