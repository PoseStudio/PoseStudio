// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file assetmanagerscope.cpp
 * @brief The scopes the application builds an AssetManagerWidget with. See the header.
 */

#include "assetmanagerscope.h"

#include "librarypaths.h"

#include <QCoreApplication>

AssetManagerScope AssetManagerScope::assetManager() {
    return {};
}

AssetManagerScope AssetManagerScope::materialsLibrary() {
    AssetManagerScope scope;
    scope.collections = QStringLiteral("materials");
    // Resolved on every call: the user library is looked up in the database (cached, and the
    // cache dropped when a library is added or removed), and its folder is created if it is
    // missing, so the tab always has a root to save into. The stock materials of the built-in
    // library come first, named by their libraries (both folders are called "Materials").
    scope.roots = []() { return LibraryPaths::materialsLibraryRoots(); };
    scope.rootLabel = [](const QString& root) { return LibraryPaths::materialsRootLabel(root); };
    // The widget's translation context: these are its strings, said once per scope.
    scope.searchPlaceholder = QCoreApplication::translate("AssetManagerWidget", "Search materials...");
    return scope;
}
