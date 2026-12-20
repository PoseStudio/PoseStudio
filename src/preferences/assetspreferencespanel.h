// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file assetspreferencespanel.h
 * @brief "Assets" page of the Preferences dialog: manages the AssetLibraries table that
 *        drives which folders the Asset Manager browses.
 */

#ifndef ASSETSPREFERENCESPANEL_H
#define ASSETSPREFERENCESPANEL_H

#include "preferencespanel.h"

class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;

/// Lists registered, user-manageable asset library folders and lets the user add or remove
/// them. The built-in library ("Built-In", shipped with the app) is excluded here — it's not
/// user-manageable — though it still appears in the Asset Manager tree itself.
class AssetsPreferencesPanel : public PreferencesPanel {
    Q_OBJECT

public:
    explicit AssetsPreferencesPanel(QWidget* parent = nullptr);

signals:
    /// Emitted whenever a library is added or removed, so the live Asset Manager tree
    /// (which has its own in-memory copy) knows to refresh.
    void librariesChanged();

    /// Emitted when the user double-clicks a library row, asking to jump to it in the
    /// live Asset Manager tree.
    void navigateToLibraryRequested(const QString& path);

private:
    void reloadLibraries();
    void promptAddLibrary();
    void removeSelectedLibrary();
    /// THE AI ENHANCE MODELS FOLDER (PREF_ENHANCE_MODELS_FOLDER): the one shown, as stored or
    /// the default.
    void showEnhanceFolder();
    /// Makes @p folder the models folder ("" = the default): stored, shown, the pass's models read
    /// again (EnhanceService::refresh) when it has been used. The model files in the folder it
    /// was are not moved: the user is told so.
    void setEnhanceFolder(const QString& folder);

    QListWidget* m_libraryList = nullptr;
    QLineEdit*   m_enhanceFolder = nullptr;
    QPushButton* m_enhanceDefault = nullptr;
};

#endif // ASSETSPREFERENCESPANEL_H
