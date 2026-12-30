// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file assetmanagerwidget_menus.cpp
 * @brief AssetManagerWidget, the context menus' translation unit: the tree's and the grid's.
 *
 * Every right-click menu the Asset Manager shows is built here, per node kind (empty tree
 * space, the Favorites root, a folder of the Favorites — a Collection in the code —, a physical
 * folder; a grid folder item, empty grid space, an asset item) plus the shared "Add To
 * Favorites" submenu of a physical folder. What the user reads calls a collection a FOLDER of
 * the Favorites since the two were made one, 2026-12-29.
 * The menus share a few building blocks so their shape stays consistent: the object name that
 * gives them their QSS, the trailing "Manage Asset Folders / Refresh" pair, the Expand /
 * Collapse entries, and the "Find In Library / Browse Folder" pair for anything shown outside
 * the plain library tree. Icons come from the widget's per-instance cache rather than being
 * constructed from resource paths on every menu open. Split out of assetmanagerwidget.cpp
 * purely for size (assetmanagerwidget.h lists the four files): it is the same class, with full
 * access to its state.
 */

#include "assetmanagerwidget.h"
#include "assetdb.h"
#include "assetfolderproxymodel.h"
#include "assetgriddragcontroller.h"
#include "assetnodeids.h"
#include "assettreeview.h"
#include "builtinlibrary.h"

#include <QAction>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QListWidget>
#include <QMenu>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QUrl>
#include <algorithm>
#include <tuple>

// =============================================================================
// [ SHARED BUILDING BLOCKS ]
// =============================================================================

QMenu* AssetManagerWidget::newContextMenu(QWidget* parent) {
    QMenu* menu = new QMenu(parent);
    menu->setObjectName("AssetManagerContextMenu");
    return menu;
}

QPair<QAction*, QAction*> AssetManagerWidget::addManageRefreshActions(QMenu* menu) {
    // The folders are managed in Preferences -> Assets — the registered libraries. A browser
    // with roots of its own (the Materials Library) has none there, so it gets Refresh alone.
    QAction* manage = m_scope.hasOwnRoots()
        ? nullptr
        : menu->addAction(icon(QStringLiteral("preferences")), tr("Manage Asset Folders"));
    QAction* refresh = menu->addAction(icon(QStringLiteral("refresh")), tr("Refresh"));
    return {manage, refresh};
}

AssetManagerWidget::ExpandActions AssetManagerWidget::addExpandCollapseActions(QMenu* menu, const QModelIndex& proxyIndex, bool withBranch) {
    ExpandActions actions;
    const bool isExpanded = dirTreeView->isExpanded(proxyIndex);
    const bool hasChildren = proxyModel->hasChildren(proxyIndex);

    if (!isExpanded) {
        actions.expand = menu->addAction(icon(QStringLiteral("expand")), tr("Expand"));
        actions.expand->setEnabled(hasChildren);
    }
    if (withBranch) {
        actions.expandBranch = menu->addAction(icon(QStringLiteral("expand-branch")), tr("Expand Branch"));
        actions.expandBranch->setEnabled(hasChildren);
    }
    if (isExpanded) {
        actions.collapse = menu->addAction(icon(QStringLiteral("collapse")), tr("Collapse"));
    }
    return actions;
}

bool AssetManagerWidget::handleExpandCollapse(QAction* selected, const ExpandActions& actions, const QModelIndex& proxyIndex) {
    if (!selected) return false;
    if (actions.expand && selected == actions.expand) { dirTreeView->expand(proxyIndex); return true; }
    if (actions.collapse && selected == actions.collapse) { collapseNodeRecursively(proxyIndex); return true; }
    if (actions.expandBranch && selected == actions.expandBranch) { expandNodeRecursively(proxyIndex); return true; }
    return false;
}

QPair<QAction*, QAction*> AssetManagerWidget::addFindAndBrowseActions(QMenu* menu) {
    QAction* find = menu->addAction(icon(QStringLiteral("tree")), tr("Find In Library"));
    QAction* browse = menu->addAction(icon(QStringLiteral("browse-folder")), tr("Browse Folder"));
    return {find, browse};
}

/**
 * @brief Expands a node and all nested subdirectories in a single batched paint pass.
 */
void AssetManagerWidget::expandNodeRecursively(const QModelIndex &proxyIndex) {
    dirTreeView->setUpdatesEnabled(false);
    dirTreeView->expandRecursively(proxyIndex);
    dirTreeView->setUpdatesEnabled(true);
}

/**
 * @brief Recursively collapses a node and resets the expansion state of its active children.
 */
void AssetManagerWidget::collapseNodeRecursively(const QModelIndex &proxyIndex) {
    int childCount = proxyModel->rowCount(proxyIndex);

    for (int i = 0; i < childCount; ++i) {
        QModelIndex childIndex = proxyModel->index(i, 0, proxyIndex);

        if (dirTreeView->isExpanded(childIndex)) {
            collapseNodeRecursively(childIndex);
        }
    }

    dirTreeView->collapse(proxyIndex);
}

/**
 * @brief Builds the "Add To Favorites" submenu of a physical folder: a pinned "Favorites" entry
 *        (a folder of that name at the top of the Favorites) followed by every folder of the
 *        Favorites (shown by full path: the new folder goes inside it). Each entry turns the
 *        library folder into a folder of the Favorites holding its assets (see
 *        addFolderAsCollection). Caller owns the menu.
 */
QMenu* AssetManagerWidget::buildAddToCollectionMenu(QWidget* parentMenu, const QString& folderPath) {
    QMenu *addMenu = newContextMenu(parentMenu);
    addMenu->setTitle(tr("Add To Favorites"));
    addMenu->setIcon(icon(QStringLiteral("collections")));

    QAction *newCollAction = addMenu->addAction(tr("Favorites"));
    newCollAction->setToolTip(tr("A folder of the Favorites with this folder's name and its assets."));
    connect(newCollAction, &QAction::triggered, this, [this, folderPath]() {
        int cid = addFolderAsCollection(folderPath, 0);
        if (cid > 0) navigateToCollectionNode(cid);
    });

    const QList<QPair<int, QString>> collections = collectionPathList();
    if (!collections.isEmpty()) addMenu->addSeparator();

    for (const auto& [colId, colPath] : collections) {
        QAction *addAction = addMenu->addAction(colPath);
        connect(addAction, &QAction::triggered, this, [this, folderPath, colId]() {
            int cid = addFolderAsCollection(folderPath, colId);
            if (cid > 0) navigateToCollectionNode(cid);
        });
    }

    return addMenu;
}

// =============================================================================
// [ TREE CONTEXT MENUS ]
// =============================================================================

/**
 * @brief Constructs and routes right-click context menus based on the data type of the clicked node.
 */
void AssetManagerWidget::onContextMenuRequested(const QPoint &pos) {
    QModelIndex proxyIndex = dirTreeView->indexAt(pos);
    const QPoint globalPos = dirTreeView->viewport()->mapToGlobal(pos);

    // Empty space below the rows.
    if (!proxyIndex.isValid()) {
        showTreeEmptyMenu(globalPos);
        return;
    }

    const QString folderPath = proxyIndex.data(Qt::UserRole).toString();

    // Prevent context menus on non-interactive structural nodes
    if (AssetNode::isStructural(folderPath)) {
        return;
    }

    // One menu per kind of row.
    if (folderPath == AssetNode::FAVORITES_ROOT) showFavoritesMenu(proxyIndex, globalPos);
    else if (AssetNode::isCollection(folderPath)) showCollectionMenu(proxyIndex, globalPos);
    else showTreeFolderMenu(proxyIndex, globalPos);
}

// EMPTY SPACE (a background click in the tree).
void AssetManagerWidget::showTreeEmptyMenu(const QPoint& globalPos) {
    QMenu* emptyMenu = newContextMenu(this);
    const auto [manageFoldersAction, refreshAction] = addManageRefreshActions(emptyMenu);
    QAction *selectedAction = emptyMenu->exec(globalPos);
    emptyMenu->deleteLater();

    if (manageFoldersAction && selectedAction == manageFoldersAction) {
        emit manageAssetFoldersRequested();
    } else if (selectedAction == refreshAction) {
        refreshAssetManager();
    }
}

// THE "FAVORITES" ROOT: its folders (the collections) hang under it. (It had Refresh alone, and
// the folders a "Collections" root of their own, until the two were made one on 2026-12-29.)
void AssetManagerWidget::showFavoritesMenu(const QModelIndex& proxyIndex, const QPoint& globalPos) {
    QMenu* rootMenu = newContextMenu(this);

    const ExpandActions expandActions = addExpandCollapseActions(rootMenu, proxyIndex, false);

    rootMenu->addSeparator();
    QAction *newCollAction = rootMenu->addAction(icon(QStringLiteral("add-col")), tr("New Folder"));

    rootMenu->addSeparator();
    const auto [manageFoldersAction, refreshAction] = addManageRefreshActions(rootMenu);

    QAction *selectedAction = rootMenu->exec(globalPos);
    rootMenu->deleteLater();

    if (handleExpandCollapse(selectedAction, expandActions, proxyIndex)) return;
    if (selectedAction == newCollAction) {
        int cid = createNewCollection(0);
        if (cid > 0) navigateToCollectionNode(cid, true);
    }
    else if (manageFoldersAction && selectedAction == manageFoldersAction) emit manageAssetFoldersRequested();
    else if (selectedAction == refreshAction) refreshAssetManager();
}

// Deletable when it SHOWS nothing: no sub-collection, and no item whose file is still there.
// (By the ROWS it could not be: when every filed file has gone — content moved or renamed in a
// file manager, a library on another drive letter — the grid is empty, so there is nothing to
// "Remove From Folder", and the folder stayed for ever. Its dead rows go with it:
// AssetDb::deleteCollection.) A count that cannot be read keeps the entry off.
bool AssetManagerWidget::collectionShowsNothing(int collectionId) const {
    if (AssetDb::subCollectionCount(collectionId) != 0) return false;
    const int rows = AssetDb::collectionItemCount(collectionId);
    if (rows <= 0) return rows == 0;
    const QStringList items = AssetDb::collectionItemPaths(collectionId);
    return items.size() == rows && std::none_of(items.cbegin(), items.cend(), [](const QString& path) {
        return QFileInfo::exists(path);
    });
}

void AssetManagerWidget::deleteCollectionAndRow(int collectionId) {
    // The DB delete is one transaction; the tree row only goes once it succeeded, and the grid
    // is only reset when it was showing THIS collection: deleting an empty collection while
    // browsing a library folder must leave that folder on screen.
    if (!AssetDb::deleteCollection(collectionId)) return; // logged
    QStandardItem *collItem = findCollectionTreeItem(collectionId);
    const bool wasShown = (m_currentFolderPath == AssetNode::collectionPath(collectionId));
    // The row is the tree's current one (the right-click that opened its menu made it so), and
    // a view whose current row is removed makes a NEIGHBOUR current: unguarded, that read as the
    // user going there, and the grid switched to a sibling collection.
    m_selectingProgrammatically = true;
    if (collItem && collItem->parent()) collItem->parent()->removeRow(collItem->row());
    m_selectingProgrammatically = false;
    if (wasShown) {
        deselectTree();
        resetGridView();
    } else {
        reselectShownRow(); // (the highlight back on what the grid still shows)
    }
}

// ONE FOLDER OF THE FAVORITES — a collection (at any depth).
void AssetManagerWidget::showCollectionMenu(const QModelIndex& proxyIndex, const QPoint& globalPos) {
    const QString folderPath = proxyIndex.data(Qt::UserRole).toString();
    const int collId = AssetNode::collectionId(folderPath);

    QMenu* collMenu = newContextMenu(this);

    QAction *renameAction = collMenu->addAction(icon(QStringLiteral("rename")), tr("Rename Folder"));
    QAction *deleteAction = collMenu->addAction(tr("Delete Folder"));
    deleteAction->setToolTip(tr("Only a folder that shows nothing: no subfolder and no asset."));
    deleteAction->setEnabled(collectionShowsNothing(collId));
    collMenu->addSeparator();

    const ExpandActions expandActions = addExpandCollapseActions(collMenu, proxyIndex, false);

    collMenu->addSeparator();
    QAction *newSubCollAction = collMenu->addAction(icon(QStringLiteral("add-col")), tr("New Subfolder"));

    collMenu->addSeparator();
    const auto [manageFoldersAction, refreshAction] = addManageRefreshActions(collMenu);

    QAction *selectedAction = collMenu->exec(globalPos);
    collMenu->deleteLater();

    if (renameAction && selectedAction == renameAction) {
        dirTreeView->edit(proxyIndex);
    } else if (deleteAction && selectedAction == deleteAction) {
        deleteCollectionAndRow(collId);
    } else if (handleExpandCollapse(selectedAction, expandActions, proxyIndex)) {
        return;
    } else if (selectedAction == newSubCollAction) {
        int cid = createNewCollection(collId);
        if (cid > 0) navigateToCollectionNode(cid, true);
    } else if (manageFoldersAction && selectedAction == manageFoldersAction) {
        emit manageAssetFoldersRequested();
    } else if (selectedAction == refreshAction) {
        refreshAssetManager();
    }
}

// A PHYSICAL FOLDER: a library root, a folder below one, or a search result.
void AssetManagerWidget::showTreeFolderMenu(const QModelIndex& proxyIndex, const QPoint& globalPos) {
    const QString folderPath = proxyIndex.data(Qt::UserRole).toString();
    // A folder row lives either under a library root or under Search Results (the Favorites'
    // folders are no library folders), so "outside the library tree" here means a search result.
    QStandardItem *clickedItem = dirModel->itemFromIndex(proxyModel->mapToSource(proxyIndex));
    const bool outsideLibraryTree = (contextForTreeItem(clickedItem) != BrowseContext::Library);

    QMenu* contextMenu = newContextMenu(this);

    QAction *findInLibraryAction = nullptr;
    QAction *browseAction = nullptr;

    if (outsideLibraryTree) {
        std::tie(findInLibraryAction, browseAction) = addFindAndBrowseActions(contextMenu);
        contextMenu->addSeparator();
    }

    QMenu *addToCollMenu = buildAddToCollectionMenu(contextMenu, folderPath);
    contextMenu->addAction(addToCollMenu->menuAction());
    contextMenu->addSeparator();

    if (!outsideLibraryTree) {
        browseAction = contextMenu->addAction(icon(QStringLiteral("browse-folder")), tr("Browse Folder"));
        contextMenu->addSeparator();
    }

    // Packages (assetpackage.h): this folder zipped with everything in it, or a package unpacked
    // into it — the second not in the built-in library of an installed copy, where nothing is to
    // be put (the entries that write are left out there, as addFileActions leaves its own out:
    // offered, it could only answer with a refusal).
    QAction *exportPackageAction = contextMenu->addAction(icon(QStringLiteral("export")), tr("Export Package..."));
    QAction *installPackageAction = BuiltInLibrary::readOnly(folderPath)
        ? nullptr
        : contextMenu->addAction(icon(QStringLiteral("import")), tr("Install Package..."));
    contextMenu->addSeparator();

    const ExpandActions expandActions = addExpandCollapseActions(contextMenu, proxyIndex, true);
    contextMenu->addSeparator();
    const auto [manageFoldersAction, refreshAction] = addManageRefreshActions(contextMenu);

    QAction *selectedAction = contextMenu->exec(globalPos);
    contextMenu->deleteLater();

    if (findInLibraryAction && selectedAction == findInLibraryAction)
        navigateToFolderInTree(folderPath);
    else if (handleExpandCollapse(selectedAction, expandActions, proxyIndex)) return;
    else if (selectedAction == browseAction) QDesktopServices::openUrl(QUrl::fromLocalFile(folderPath));
    else if (selectedAction == exportPackageAction) exportPackageOf(folderPath);
    else if (installPackageAction && selectedAction == installPackageAction) installPackageInto(folderPath);
    else if (manageFoldersAction && selectedAction == manageFoldersAction) emit manageAssetFoldersRequested();
    else if (selectedAction == refreshAction) refreshAssetManager();
}

// =============================================================================
// [ GRID CONTEXT MENUS ]
// =============================================================================
// "Refresh" means ONE thing in every menu, the tree's and the grid's: the disk is read again —
// tree rows, folder icons and the grid (refreshAssetManager, which keeps the user's place). The
// grid's entries used to read the grid alone: a material dropped into an empty category showed in
// the grid while its tree row stayed greyed "empty", and new subfolders were missing from the tree.

/**
 * @brief Constructs and routes right-click context menus for the asset grid.
 */
void AssetManagerWidget::onGridContextMenuRequested(const QPoint &pos) {
    // A right-click mid-drag already cancelled the drag (AssetGridDragController); should a
    // platform deliver the menu request first, don't open a menu over a live drag.
    if (m_gridDrag->dragging()) return;

    QListWidgetItem *item = assetListWidget->itemAt(pos);
    const QPoint globalPos = assetListWidget->viewport()->mapToGlobal(pos);

    // One menu per kind of thing under the cursor.
    if (!item) showGridEmptyMenu(globalPos);
    else if (item->data(AssetGridRole::ItemKind).toString() == kFolderItemKind) showGridFolderMenu(item, globalPos);
    else showGridAssetMenu(item, globalPos);
}

// A FOLDER ITEM of the grid.
void AssetManagerWidget::showGridFolderMenu(QListWidgetItem* item, const QPoint& globalPos) {
    const QString folderPath = item->data(AssetGridRole::FilePath).toString();
    // (A folder item is shown by a folder: in the library tree, or as a search result — where
    // "Find In Library" takes it to its place in the tree.)
    const bool outsideLibraryTree = (shownContext() != BrowseContext::Library);

    QMenu* folderMenu = newContextMenu(this);

    QAction *openAction = folderMenu->addAction(icon(QStringLiteral("open-item")), tr("Open"));

    QAction *findInLibraryAction = nullptr;
    QAction *browseAction = nullptr;
    if (outsideLibraryTree)
        std::tie(findInLibraryAction, browseAction) = addFindAndBrowseActions(folderMenu);
    folderMenu->addSeparator();

    QMenu *addMenu = buildAddToCollectionMenu(folderMenu, folderPath);
    folderMenu->addMenu(addMenu);

    if (!outsideLibraryTree)
        browseAction = folderMenu->addAction(icon(QStringLiteral("browse-folder")), tr("Browse Folder"));
    folderMenu->addSeparator();
    QAction *exportPackageAction = folderMenu->addAction(icon(QStringLiteral("export")), tr("Export Package..."));
    folderMenu->addSeparator();
    QAction *refreshAction = folderMenu->addAction(icon(QStringLiteral("refresh")), tr("Refresh"));

    QAction *selected = folderMenu->exec(globalPos);
    folderMenu->deleteLater();
    if (selected != nullptr && selected == exportPackageAction) {
        exportPackageOf(folderPath);
        return;
    }

    if (selected == openAction) {
        deselectTree();
        displayFolder(folderPath);
    } else if (findInLibraryAction && selected == findInLibraryAction) {
        navigateToFolderInTree(folderPath);
    } else if (selected == browseAction) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folderPath));
    } else if (selected == refreshAction) {
        refreshAssetManager();
    }
}

// EMPTY SPACE (a background click in the grid).
void AssetManagerWidget::showGridEmptyMenu(const QPoint& globalPos) {
    QMenu* emptyMenu = newContextMenu(this);

    // Browse the physical folder currently shown in the grid. Disabled when nothing is
    // displayed, or when the grid is showing a virtual source (Favorites / a Collection,
    // which has no single on-disk folder to open).
    QAction *browseAction = emptyMenu->addAction(icon(QStringLiteral("browse-folder")), tr("Browse Folder"));
    const bool hasPhysicalFolder = !m_currentFolderPath.isEmpty()
        && !AssetNode::isVirtual(m_currentFolderPath)
        && QDir(m_currentFolderPath).exists();
    browseAction->setEnabled(hasPhysicalFolder);

    // Packages: the folder shown, zipped; or a package unpacked into it.
    emptyMenu->addSeparator();
    QAction *exportPackageAction = emptyMenu->addAction(icon(QStringLiteral("export")), tr("Export Package..."));
    // (No "Install Package..." in the built-in library of an installed copy: see the tree's folder menu.)
    QAction *installPackageAction = (hasPhysicalFolder && BuiltInLibrary::readOnly(m_currentFolderPath))
        ? nullptr
        : emptyMenu->addAction(icon(QStringLiteral("import")), tr("Install Package..."));
    exportPackageAction->setEnabled(hasPhysicalFolder);
    if (installPackageAction) installPackageAction->setEnabled(hasPhysicalFolder);

    emptyMenu->addSeparator();
    QAction *refreshAction = emptyMenu->addAction(icon(QStringLiteral("refresh")), tr("Refresh"));
    QAction *selectedAction = emptyMenu->exec(globalPos);
    emptyMenu->deleteLater();

    if (selectedAction == browseAction) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_currentFolderPath));
    } else if (selectedAction == exportPackageAction) {
        exportPackageOf(m_currentFolderPath);
    } else if (installPackageAction && selectedAction == installPackageAction) {
        installPackageInto(m_currentFolderPath);
    } else if (selectedAction == refreshAction) {
        refreshAssetManager();
    }
}

// AN ASSET ITEM.
void AssetManagerWidget::showGridAssetMenu(QListWidgetItem* item, const QPoint& globalPos) {
    const QString fullPath = item->data(AssetGridRole::FilePath).toString();
    const QString folderPath = QFileInfo(fullPath).absolutePath();
    // What the Favorites entries name the asset by: the path it is filed under (see filedPath).
    // The file itself — Open, Browse Folder, the file operations — is fullPath.
    const QString filedAs = filedPath(item);

    QMenu* itemMenu = newContextMenu(this);

    // Action 1: Open
    QAction *openAction = itemMenu->addAction(icon(QStringLiteral("open-item")), tr("Open"));

    // Detect collection context and add collection-specific actions immediately after Open
    QAction *removeFromColAction = nullptr;
    QAction *findInLibraryAction = nullptr;
    QAction *browseAction = nullptr;
    QAction *openElsewhereAction = nullptr; // the operating system's application for the file: after Browse Folder
    const int currentCollectionId = AssetNode::collectionId(m_currentFolderPath); // -1 outside a collection

    // What the GRID shows decides the menu (shownContext) — not the tree's current row, which a
    // right-click on another row moves without the grid following: asked of the tree, an asset
    // of a plain folder was offered "Remove From Favorites" after a right-click on Favorites.
    const BrowseContext browseContext = shownContext();
    const bool inFavoritesView = (browseContext == BrowseContext::Favorites);

    // Find In Library / Browse Folder apply to any asset shown outside the plain Library tree
    // (the Favorites and their folders, Search Results).
    const bool outsideLibraryTree = (browseContext != BrowseContext::Library);
    if (outsideLibraryTree) {
        std::tie(findInLibraryAction, browseAction) = addFindAndBrowseActions(itemMenu);
        openElsewhereAction = itemMenu->addAction(tr("Open in Default Application"));
    }

    itemMenu->addSeparator();

    // "Add To Favorites" (the Favorites' own list) sits directly above the folder submenu
    // wherever the asset is shown outside the Favorites and their folders; there the submenus
    // are Move To and Copy To instead, and the removal comes further down.
    QAction *addToFavAction = nullptr;
    if (!inFavoritesView && currentCollectionId == -1)
        addToFavAction = itemMenu->addAction(icon(QStringLiteral("favorite")), tr("Add To Favorites"));

    // Action 2: the folder sub-menus (Add To Favorites Folder, or Move To and Copy To).
    addCollectionFilingMenus(itemMenu, filedAs, inFavoritesView, currentCollectionId);

    // Action 3: Browse Folder (already added at the top when inside Collections/Search Results)
    if (!outsideLibraryTree) {
        browseAction = itemMenu->addAction(icon(QStringLiteral("browse-folder")), tr("Browse Folder"));
        openElsewhereAction = itemMenu->addAction(tr("Open in Default Application"));
    }

    if (currentCollectionId != -1)
        removeFromColAction = itemMenu->addAction(icon(QStringLiteral("unfavorite")), tr("Remove From Folder"));

    // The Favorites view's counterpart of "Add To Favorites" above: removal, placed after the
    // folder entries like "Remove From Folder".
    QAction *removeFromFavAction = nullptr;
    if (inFavoritesView)
        removeFromFavAction = itemMenu->addAction(icon(QStringLiteral("unfavorite")), tr("Remove From Favorites"));

    // An asset of PoseStudio's own (a saved material): its file operations (assetfileops.h).
    const FileActions fileActions = addFileActions(itemMenu, fullPath);

    itemMenu->addSeparator();

    // Action 4: Refresh
    QAction *refreshAction = itemMenu->addAction(icon(QStringLiteral("refresh")), tr("Refresh"));

    // --- Execute Menu & Handle Clicks ---
    QAction *selectedAction = itemMenu->exec(globalPos);
    itemMenu->deleteLater();

    if (handleFileAction(selectedAction, fileActions, fullPath)) {
        return;
    }
    if (selectedAction == openAction) {
        // What a double-click does: a model, a figure or a scene is imported, a material applied,
        // a script followed as the link it is — and only a file PoseStudio does not open itself
        // goes to the application that owns it. (Until 2026-12-01 everything but a saved material
        // went there: "Open" on a figure or a script started another application, the very thing
        // the double-click was taught not to do.)
        openAsset(fullPath);
    }
    else if (openElsewhereAction && selectedAction == openElsewhereAction) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(fullPath)); // the user's own choice, by name
    }
    else if (removeFromColAction && selectedAction == removeFromColAction) {
        if (removeAssetFromCollection(filedAs, currentCollectionId)) refreshCurrentView();
    }
    else if (addToFavAction && selectedAction == addToFavAction) {
        AssetDb::addFavorite(filedAs);
    }
    else if (removeFromFavAction && selectedAction == removeFromFavAction) {
        if (AssetDb::removeFavorite(filedAs)) refreshCurrentView(); // instantly drop it from the Favorites grid
    }
    else if (findInLibraryAction && selectedAction == findInLibraryAction) {
        navigateToFolderInTree(folderPath);
    }
    else if (selectedAction == browseAction) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folderPath));
    }
    else if (selectedAction == refreshAction) {
        refreshAssetManager();
    }
}

// The asset menu's folder sub-menus. For an asset shown outside the Favorites (its library
// folder, a search): "Add To Favorites Folder" — New Folder, then every folder of the Favorites.
// For one shown in the Favorites' own list (inFavorites) or in one of its folders
// (currentCollectionId): "Move To" and "Copy To", whose entries are the Favorites' own list
// (unless that is where it is shown) and every folder but the one it is shown in. `fullPath` is
// the path the asset is FILED under (filedPath): the row a move takes it out of.
void AssetManagerWidget::addCollectionFilingMenus(QMenu* itemMenu, const QString& fullPath, bool inFavorites, int currentCollectionId) {
    const QList<QPair<int, QString>> collections = collectionPathList();
    const bool filed = inFavorites || currentCollectionId != -1;

    if (!filed) {
        QMenu* addMenu = newContextMenu(itemMenu);
        addMenu->setTitle(tr("Add To Favorites Folder"));
        addMenu->setIcon(icon(QStringLiteral("collections")));

        // "New Folder" always at the top: a new folder at the top of the Favorites, the asset in it.
        QAction *newCollAction = addMenu->addAction(tr("New Folder"));
        connect(newCollAction, &QAction::triggered, this, [this, fullPath]() {
            int cid = createNewCollection(0);
            if (cid > 0 && addAssetToCollection(fullPath, cid)) navigateToCollectionNode(cid, true);
        });
        if (!collections.isEmpty()) addMenu->addSeparator();
        for (const auto& [colId, colPath] : collections) {
            QAction *addAction = addMenu->addAction(colPath);
            connect(addAction, &QAction::triggered, this, [this, colId, fullPath]() {
                if (addAssetToCollection(fullPath, colId)) navigateToCollectionAssetItem(colId, fullPath);
            });
        }
        itemMenu->addMenu(addMenu);
        return;
    }

    QMenu* moveMenu = newContextMenu(itemMenu);
    moveMenu->setTitle(tr("Move To"));
    moveMenu->setIcon(icon(QStringLiteral("collections")));
    QMenu* copyMenu = newContextMenu(itemMenu);
    copyMenu->setTitle(tr("Copy To"));
    copyMenu->setIcon(icon(QStringLiteral("collections")));

    AssetDb::Filing from;
    if (inFavorites) from.favorites = true;
    else from.collectionId = currentCollectionId;

    // A move takes the asset out of where it is shown and into the destination in ONE
    // transaction, then the grid is read again so it visibly leaves the current view; a copy
    // files it there too, and it stays in the current view.
    auto addDestination = [&](const QString& label, const AssetDb::Filing& to) {
        QAction *moveAction = moveMenu->addAction(label);
        connect(moveAction, &QAction::triggered, this, [this, fullPath, from, to]() {
            if (!AssetDb::moveItem(fullPath, from, to)) return; // logged; nothing changed
            if (from.collectionId > 0) refreshCollectionNode(from.collectionId);
            if (to.collectionId > 0) refreshCollectionNode(to.collectionId);
            refreshCurrentView();
        });
        QAction *copyAction = copyMenu->addAction(label);
        connect(copyAction, &QAction::triggered, this, [this, fullPath, to]() {
            if (to.favorites) AssetDb::addFavorite(fullPath);
            else addAssetToCollection(fullPath, to.collectionId);
        });
    };

    bool any = false;
    if (!inFavorites) {
        AssetDb::Filing toFavorites;
        toFavorites.favorites = true;
        addDestination(tr("Favorites"), toFavorites);
        any = true;
        if (collections.size() > 1) { moveMenu->addSeparator(); copyMenu->addSeparator(); }
    }
    for (const auto& [colId, colPath] : collections) {
        if (colId == currentCollectionId) continue; // (not the folder the asset is shown in)
        AssetDb::Filing to;
        to.collectionId = colId;
        addDestination(colPath, to);
        any = true;
    }
    if (!any) {
        moveMenu->setEnabled(false);
        copyMenu->setEnabled(false);
    }
    itemMenu->addMenu(moveMenu);
    itemMenu->addMenu(copyMenu);
}
