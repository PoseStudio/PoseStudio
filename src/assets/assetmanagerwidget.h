// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file assetmanagerwidget.h
 * @brief The Asset Manager side panel: the directory/collections tree over the thumbnail grid.
 *
 * This is the one class the rest of the app sees (main.cpp builds it, MenuManager wires its
 * signals) — and it is built MORE THAN ONCE: the Asset Manager tab and the Materials Library
 * tab are two instances of it, told apart by nothing but the AssetManagerScope each is given
 * (assetmanagerscope.h: which folders are the roots, whose collections it shows). Everything
 * below is therefore per instance, and anything added here is added to both tabs.
 *
 * It composes the module's parts, each in its own file, and owns the STATE that ties them
 * together (which source is displayed, the tree's section roots, the cached library list):
 * - AssetTreeView over a QStandardItemModel wrapped by AssetFolderProxyModel (folder hit icons,
 *   collection drag-reparent), painted by AssetTreeDelegate;
 * - the QListWidget grid painted by AssetGridDelegate, fed by AssetThumbnailLoader, with the
 *   hand-rolled drag in AssetGridDragController and the floating CustomToolTip;
 * - AssetBreadcrumbLabel as the grid's title;
 * - the data layer: AssetScan (the filesystem), AssetDb (collections/favorites SQL),
 *   core/assetlibraries.h (library folders), the asset store with its file operations and
 *   packages (assetstore.h, assetfileops.h, assetpackage.h) and AssetScriptLink (a
 *   content-library script read as the link it is), with assetnodeids.h as the shared
 *   vocabulary.
 * The tree mixes physical library folders with virtual, DB-backed rows (Search Results,
 * Favorites, nested Collections), all told apart by the node id in Qt::UserRole; the grid shows
 * whichever source is selected. Physical folders are lazy-loaded on expand; Favorites and
 * Collections keep a user-defined drag order.
 *
 * The class is FOUR translation units, split for size:
 *   assetmanagerwidget.cpp        setup, the grid, opening an asset, collections and favorites
 *   assetmanagerwidget_tree.cpp   the tree: build / refresh, lazy loading, search, navigation
 *   assetmanagerwidget_menus.cpp  the context menus
 *   assetmanagerwidget_files.cpp  an asset's file operations and packages
 */

#ifndef ASSETMANAGERWIDGET_H
#define ASSETMANAGERWIDGET_H

#include <QHash>
#include <QIcon>
#include <QList>
#include <QModelIndex>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QWidget>

#include "assetmanagerscope.h"

namespace AssetStore {
struct Result; // what a file operation did (assetstore.h)
}

// Forward declarations drastically improve project compilation times
class AssetBreadcrumbLabel;
class AssetFolderProxyModel;
class AssetGridDragController;
class AssetThumbnailLoader;
class AssetTreeView;
class CustomToolTip;
class QAction;
class QDir;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QPushButton;
class QShowEvent;
class QStandardItem;
class QStandardItemModel;

/**
 * @class AssetManagerWidget
 * @brief The main side-panel widget managing the directory tree and the asset thumbnail grid.
 */
class AssetManagerWidget : public QWidget {
    Q_OBJECT

public:
    /// `scope` says what this instance browses: by default the Asset Manager (every registered
    /// asset library); AssetManagerScope::materialsLibrary() makes the Materials Library tab.
    explicit AssetManagerWidget(const AssetManagerScope& scope = AssetManagerScope::assetManager(),
                                QWidget *parent = nullptr);
    ~AssetManagerWidget() override;

    /// Clears the directory tree and rebuilds it from the database and the disk, keeping what
    /// the user has on screen where it still exists: the expanded rows, the selection, the
    /// source the grid shows and an active search's results. Also re-reads the library list.
    void refreshAssetManager();

    /// refreshAssetManager() for a change made ELSEWHERE — a file operation in the other library
    /// tab, a material saved from the Materials tab: at once while this browser is on show, else
    /// when it next is (showEvent; or before it is next asked to go somewhere). Rebuilding a
    /// hidden tab's tree and reading its grid's thumbnails again INSIDE another tab's operation
    /// was that operation's latency, for a picture nobody was looking at.
    void refreshWhenShown();

    /// Selects and displays a top-level library's own root node (e.g. from Preferences'
    /// Assets list). Unlike navigateToFolderInTree, the target is the library root itself,
    /// not a descendant of it.
    void navigateToLibraryRoot(const QString& libraryPath);

    /// Opens a file the way double-clicking it in the grid does: whatever PoseStudio opens itself
    /// (openWithinApp), and anything else in the operating system's application for it.
    void openAsset(const QString& path);

    /// THE ROUTER: opens `path` if it is a file PoseStudio opens itself, and says whether it was —
    /// false, with nothing done, for any other file. A model, a figure or a splat scene goes to
    /// the viewport through the import*Requested signals; a material — a saved one (`.psm`), a
    /// MaterialX document, a content library's shader preset (a `.duf` that is one: the file is
    /// asked) — is applied (applyMaterialRequested); a pose is applied (applyPoseRequested), a
    /// project opened (openProjectRequested), a panorama made the environment
    /// (environmentRequested), a picture in a Backdrops folder made the backdrop
    /// (backdropRequested) — each of those four only while something is connected to its
    /// signal; a content-library script is followed as the link it is (openScriptLink).
    /// Public for the command line ("open with"), whose files take this same path and must
    /// never be handed to the operating system; what a script link leads to goes through here
    /// for the same reason.
    bool openWithinApp(const QString& path);

    /// The scripted in-app test's door to an asset's file operations (the script's `asset`
    /// command; assetmanagerwidget_files.cpp): `words` = rename <file> <name> | duplicate <file>
    /// | move <file> <folder> | delete <file> | export <file or folder> <zip> | install <zip>
    /// <folder> [replace], with absolute paths. What the context menu's entries do, without
    /// their dialogs; the outcome is logged. The same door takes the steps that drive the
    /// BROWSER ITSELF (runBrowserStep: show / mark / expand / refresh / state — none of which
    /// writes the database).
    void runFileOperation(const QStringList& words);

signals:
    /// Emitted when the user picks "Manage Asset Folders" from a tree context menu, so
    /// whatever owns the Preferences dialog can open it directly to the Assets tab. Never
    /// emitted by a browser with roots of its own: its menus have no such entry.
    void manageAssetFoldersRequested();

    /// Emitted when the user double-clicks an importable model asset (e.g. an .obj) in the grid,
    /// so the owner can load it into the 3D viewport. Carries the asset's absolute file path.
    void importModelRequested(const QString& path);

    /// Emitted when the user double-clicks a character-figure asset (`.duf`/`.dsf`) in the grid, so
    /// the owner can import it into the 3D viewport. Carries the asset's absolute file path.
    void importFigureRequested(const QString& path);

    /// Emitted when the user double-clicks a Gaussian splat scene (`.ply` / `.splat` / `.spz`)
    /// in the grid.
    void importSplatRequested(const QString& path);

    /// Emitted when the user double-clicks a material in the grid — a saved one (`.psm`), a
    /// MaterialX document (`.mtlx`) or a content library's shader preset (a `.duf` that is one):
    /// the owner puts it on the selected object's zone (the Materials tab's).
    void applyMaterialRequested(const QString& path);

    /// Emitted when the user opens a pose file (`.pose`): the owner applies it to the figure
    /// that is being posed, as File -> Load Pose does.
    void applyPoseRequested(const QString& path);

    /// Emitted when the user opens a project (`.pss`): the owner opens it as File -> Open does,
    /// behind its unsaved-changes question.
    void openProjectRequested(const QString& path);

    /// Emitted when the user opens a panorama (`.hdr` / `.exr`): the owner makes it the scene's
    /// environment, as a pick in the Environment tab does.
    void environmentRequested(const QString& path);

    /// Emitted when the user opens a picture in a Backdrops folder (AssetScan::inBackdropsFolder):
    /// the owner makes it the image backdrop, as a pick in the Environment tab does.
    void backdropRequested(const QString& path);
    // (The four above are emitted only while a receiver is connected — isSignalConnected: a
    // browser nobody listens to hands such a file to the operating system, as it always did.)

    /// Emitted after this browser renamed, duplicated, moved or deleted an asset's files, or
    /// installed a package: another browser that may be showing the same folder reads it again.
    void assetFilesChanged();

private slots:
    /// A tree row was clicked: section headers toggle their expansion, everything browsable
    /// is shown in the grid.
    void onFolderSelected(const QModelIndex &index);
    /// The tree's current row moved without a click (keyboard navigation): show it in the grid.
    void onTreeCurrentChanged(const QModelIndex &current);
    void onTreeExpanded(const QModelIndex &index);

    void onContextMenuRequested(const QPoint &pos);
    void onGridContextMenuRequested(const QPoint &pos);
    /// Double-click on a grid item: a folder item opens that folder in the grid; a file goes
    /// through openAsset.
    void onGridItemDoubleClicked(QListWidgetItem *item);

    /// A tree item's data changed: for a Collection row, persists the inline rename.
    void onItemChanged(QStandardItem *item);

    /// Moves a collection (and its entire subtree) to a new parent in response to a validated
    /// drag-drop from AssetFolderProxyModel. newParentId is 0 for the Favorites row (the top).
    void reparentCollection(int collectionId, int newParentId);

private:
    /// Identifies which branch of the directory tree a node lives under, regardless of nesting
    /// depth, so context menus can tell a "real" library folder apart from a Search Results /
    /// Favorites / Collection view showing the same physical path.
    enum class BrowseContext { Library, Collection, SearchResults, Favorites };

    // --- Widgets ---
    AssetBreadcrumbLabel *titleLabel;
    QListWidget *assetListWidget;
    QLabel *infoBarLabel;        ///< Footer below the grid: "Assets: X   Folders: X   Sortable"
    QLabel *addLibraryHintLabel; ///< "Add Asset Folder" link shown over the directory tree when no library exists yet

    QLineEdit *searchInput;
    QPushButton *clearSearchButton;
    QPushButton *searchButton;

    CustomToolTip *customToolTip;       ///< Our floating interactive tooltip
    /// The grid item the visible tooltip belongs to. Nulled by clearGrid(), the ONE place the
    /// grid's items are deleted: it is compared against live item pointers in the grid's
    /// MouseMove handling.
    QListWidgetItem *activeToolTipItem = nullptr;

    QStandardItemModel *dirModel;
    AssetFolderProxyModel *proxyModel;
    AssetTreeView *dirTreeView;

    AssetThumbnailLoader *m_thumbnails;   ///< Off-thread thumbnail decodes; cleared by clearGrid()
    AssetGridDragController *m_gridDrag;  ///< The hand-rolled grid drag (reorder / drop onto the tree)

    // The tree's section rows. Owned by dirModel and REPLACED by every refreshAssetManager()
    // (the model is cleared); null until the first one.
    QStandardItem *searchResultsRootItem = nullptr;
    QStandardItem *searchSeparatorItem = nullptr; ///< Separator between Search Results and Favorites; hidden together with searchResultsRootItem when no search is active
    QStandardItem *favoritesRootItem = nullptr; ///< the Favorites row: its rows are the folders of the Favorites (the collections)

    // --- State ---
    /// What this instance browses (see assetmanagerscope.h). Fixed for the widget's lifetime.
    const AssetManagerScope m_scope;

    /// The library roots in display order, read once per refreshAssetManager() — the enabled
    /// asset libraries, or the scope's own roots: the search, the breadcrumb and "Find In
    /// Library" all consult it instead of re-querying.
    QStringList m_libraryPaths;

    /// False until the widget has been shown: a browser with one root of its own opens that
    /// root in the grid at its first show (not at construction, which would scan a folder and
    /// decode thumbnails for a tab nobody has looked at).
    bool m_shownOnce = false;
    /// AssetDb::favoritesRevision() as of the Favorites grid on display. Favorites are shared
    /// between the browsers: one shown again after another edited them re-reads its grid.
    int m_favoritesRevisionShown = -1;

    /// True while a search's results are on show (the Search Results section is visible).
    bool m_searchActive = false;
    /// A refresh asked for while the tab was hidden (refreshWhenShown), still to be made.
    bool m_refreshPending = false;
    /// Makes that refresh now, if one is waiting: before anything that reads the tree.
    void flushPendingRefresh();

    QString m_currentFolderPath;  ///< Node id of what the grid shows: a folder path, FAVORITES_ROOT or COLLECTION_<id>
    int m_currentAssetCount = 0;
    int m_currentFolderCount = 0; ///< Subfolder count for the currently displayed physical folder (0 for virtual sources)

    /// True while the widget itself sets the tree's current index (refresh re-select,
    /// navigate*, reparent): onTreeCurrentChanged must not also populate the grid then.
    bool m_selectingProgrammatically = false;

    /// Context-menu icons, constructed once per widget rather than per menu open.
    QHash<QString, QIcon> m_icons;
    const QIcon& icon(const QString& name);

    // --- Setup ---
    void setupUI();
    void promptAddAssetLibrary();

    // --- Tree build/refresh (assetmanagerwidget_tree.cpp, with Search and Navigation below) ---
    /// What refreshAssetManager() carries across its rebuild of the tree: what was expanded,
    /// selected and shown, and an active search's result rows (taken out of the model before it
    /// is cleared; whoever holds the state owns them until restoreSearchResults).
    struct TreeState {
        QSet<QString> expandedPaths;      ///< expanded rows outside the Search Results (node ids)
        QSet<QString> expandedResults;    ///< expanded rows under the Search Results
        bool resultsExpanded = false;     ///< the Search Results section itself was expanded
        QString selectedPath;             ///< the tree's current row (node id), or empty
        bool selectedInResults = false;   ///< ... and it was a row of the Search Results
        QString shownSource;              ///< what the grid showed (m_currentFolderPath)
        bool searchWasActive = false;
        QList<QStandardItem*> keptResults; ///< the search's rows, out of the model
    };
    // refreshAssetManager()'s steps, in order:
    TreeState captureTreeState();                        ///< reads the state; takes the result rows out
    void buildTreeSections();                            ///< Search Results, Favorites with its folders, the separators
    bool addLibraryRoots();                              ///< the library roots; true if the list of roots changed
    void restoreSearchResults(const TreeState& state);   ///< the results that are still there, back in
    void restoreTreeState(const TreeState& state);       ///< expanded rows, the selection, the grid's source
    /// The roots as they stand now: the scope's own, or the enabled asset libraries.
    QStringList currentLibraryRoots() const;
    /// What the tree, the breadcrumb and a search result call a library root: the scope's
    /// name for it where it has one (AssetManagerScope::rootLabel), the built-in library's own
    /// name for that one (BuiltInLibrary::displayName), else the folder's.
    QString libraryRootName(const QString& rootPath) const;
    // (Each of the three walks the rows under `parentProxyIndex`; the branch under `except`,
    // when one is given, is passed over — the Search Results, whose rows are folders the
    // library rows show too.)
    void saveExpandedState(const QModelIndex &parentProxyIndex, QSet<QString> &expandedPaths,
                           const QModelIndex &except = QModelIndex());
    void restoreExpandedState(const QModelIndex &parentProxyIndex, const QSet<QString> &expandedPaths,
                              const QModelIndex &except = QModelIndex());
    QModelIndex findProxyIndexByPath(const QModelIndex &parentProxyIndex, const QString &targetPath,
                                     const QModelIndex &except = QModelIndex());
    /// The tree view's (proxy) index of a row of the tree's model; invalid for a null item.
    QModelIndex proxyIndexOf(const QStandardItem* item) const;
    /// The Search Results section's row, or an invalid index before the tree is first built.
    QModelIndex searchRootIndex() const;
    /// The top-level tree row of the library registered at `libraryPath`, or an invalid index.
    QModelIndex libraryRootIndex(const QString& libraryPath) const;
    /// Builds the Favorites' folders (the collections) under the Favorites row, from one query of
    /// the whole AssetCollections table.
    void loadCollectionsTree();
    /// A fresh, editable Collection tree item tagged "COLLECTION_<id>".
    QStandardItem* makeCollectionItem(int collectionId, const QString& name) const;
    /// The tree item of a collection (any depth under the Favorites row), or nullptr.
    QStandardItem* findCollectionTreeItem(int collectionId) const;
    /// Every collection as (id, "Parent / Child" path), sorted by path, derived from the tree.
    QList<QPair<int, QString>> collectionPathList() const;
    /// Which branch of the tree `item` lives under (see BrowseContext).
    BrowseContext contextForTreeItem(QStandardItem* item) const;
    /// Which kind of source the GRID shows — what its context menus go by. Read off
    /// m_currentFolderPath, never off the tree's current row alone: that row is not always what
    /// is shown (a right-click makes a row current without showing it, and so does a collection
    /// dropped onto another). A folder is a search result's when the current row IS that folder
    /// and lies under the Search Results; else it is a library's.
    BrowseContext shownContext() const;
    /// The tree's current item, or nullptr.
    QStandardItem* currentTreeItem() const;
    /// Repaints a Collection row's hit icon after its items changed.
    void refreshCollectionNode(int collectionId);

    // --- Search ---
    void runSearch(const QString& query);
    void updateSearchVisibility(bool active);
    void collectDirectHits(const QString& folderPath, const QDir& libRootDir, QSet<QString>& added, QList<QStandardItem*>& results);

    // --- Grid display ---
    /// Shows a source in the grid: a physical folder (subfolders + assets, alphabetical) or a
    /// virtual node id (Favorites / a Collection, in the user's manual order). `title` is the
    /// virtual source's display name; when empty it is resolved from the tree.
    void displayFolder(const QString& folderPath, const QString& title = QString());
    /// Shows the tree row at `proxyIndex` in the grid, if it is browsable.
    void displayTreeIndex(const QModelIndex& proxyIndex);
    /// Re-displays whatever is currently shown (after its contents changed).
    void refreshCurrentView();
    /// Empties the grid and everything that points at its items (thumbnail jobs, tooltip).
    /// THE only place grid items are deleted.
    void clearGrid();
    /// Back to the idle state: empty grid, idle title, no current source, no info bar.
    void resetGridView();
    /// Rebuilds the "Assets: X   Folders: X   Sortable" footer, hiding any segment that isn't
    /// relevant to what's currently displayed (zero count, or a non-sortable view).
    void refreshInfoBar();
    /// The tooltip card for an asset item, built on demand from the item's roles.
    static QString assetTooltipHtml(const QListWidgetItem* item);
    /// The path a grid item is FILED under: for an item of the Favorites or of a collection the
    /// path its database row stores (AssetGridRole::FiledPath), else the file's own. Every
    /// statement that names the row — remove, move, reorder — takes this one: the row is found
    /// without case (AssetScan::resolveAssetHits) but SQL compares exactly, so after a file was
    /// renamed in case outside PoseStudio the disk's spelling names no row.
    static QString filedPath(const QListWidgetItem* item);
    /// True for any view with a manual drag order (Favorites or a Collection). Gates the
    /// drag-reorder handling and the "Sortable" info-bar label.
    bool isSortableView() const;
    /// Writes the current visual order of the grid back to FavoriteSortOrder or
    /// AssetCollectionItemSortOrder (whichever the current view backs onto), so a
    /// drag-reorder survives navigation and restarts.
    void persistGridOrder();

    // --- Navigation ---
    void deselectTree();
    /// Makes `proxyIndex` the tree's current row and scrolls it into view — WITHOUT showing it
    /// in the grid (the row is marked, the grid keeps its source).
    void makeTreeIndexCurrent(const QModelIndex& proxyIndex);
    /// Makes `proxyIndex` current, scrolls it into view and shows it in the grid.
    void selectTreeIndex(const QModelIndex& proxyIndex);
    /// Puts the tree's highlight back on the row of what the grid shows (the Favorites, a
    /// collection, a folder's row in the library tree where it is loaded), or takes it away
    /// when there is no such row. The tree is not scrolled and the grid not touched: for after
    /// a row the user did not go to has become the current one by itself.
    void reselectShownRow();
    /// The tree row of a folder that lies in a library, its ancestors expanded (and so loaded)
    /// on the way; invalid for a folder outside every library, or one that is not there.
    QModelIndex folderTreeIndex(const QString& folderPath);
    void navigateToFolderInTree(const QString& folderPath);
    /// Selects a collection's tree row (expanding the Favorites row), shows it in the grid,
    /// and optionally opens the inline rename editor on it (a freshly created folder).
    void navigateToCollectionNode(int collectionId, bool enterEditMode = false);
    void navigateToCollectionAssetItem(int collectionId, const QString& assetFullPath);

    // --- Script links (assetscriptlink.h) ---
    /// Follows a content-library script to what it links to: a folder is shown (in the tree when
    /// it lies in a library) and the character in it imported when it is the folder's only one;
    /// a file PoseStudio opens is opened (openWithinApp); a web page opens in the browser. A
    /// script that leads nowhere PoseStudio can go is explained in a message, which offers the
    /// operating system's application for the script instead — PoseStudio never runs a script,
    /// and never hands what one names to the operating system.
    void openScriptLink(const QString& scriptPath);
    /// The folders a script's content-relative path may lie under besides its own ancestors:
    /// the asset libraries and the figure content roots set in Preferences.
    QStringList scriptLinkRoots() const;

    // --- Collections & favorites ---
    /// The favorites this browser shows, in the user's order: all of them, or for a browser
    /// with roots of its own the ones that lie under those roots.
    QStringList favoritePathsInScope() const;
    /// A name no sibling collection of this browser has yet ("New Folder", "... (2)").
    QString newCollectionName(const QString& baseName, int parentCollectionId) const;
    /// Creates a collection in the database and its tree row. Returns the new id, or -1.
    int  createCollection(const QString& name, int parentCollectionId = 0);
    /// createCollection under the name every new one starts with ("New Folder", "... (2)"):
    /// what each "New Folder" entry of the Favorites runs.
    int  createNewCollection(int parentCollectionId);
    /// Adds the tree row for a collection the database already holds.
    void insertCollectionTreeItem(int collectionId, const QString& name, int parentCollectionId);
    /// Creates a new sub-collection named after `folderPath` under `parentCollectionId` (0 = top
    /// level) and fills it with the folder's own assets, ignoring subfolders. Returns the new id.
    int addFolderAsCollection(const QString& folderPath, int parentCollectionId);
    /// Files an asset into a collection and repaints the collection's row. False on failure.
    bool addAssetToCollection(const QString& filePath, int collectionId);
    bool removeAssetFromCollection(const QString& filePath, int collectionId);
    /// True when a collection SHOWS nothing — no sub-collection, and no item whose file is still
    /// there: what "Delete Collection" is offered for. False when the database cannot say.
    bool collectionShowsNothing(int collectionId) const;
    /// Deletes a collection (the database first, in one transaction; then its tree row). The
    /// grid is reset only if it was showing that collection, and never follows the tree's
    /// current row to a neighbour of the removed one.
    void deleteCollectionAndRow(int collectionId);
    /// Handles a grid asset dropped onto a Collection/Favorites tree node: ADDs it when the asset
    /// comes from a library/search view, or MOVEs it (remove-from-source + add-to-target, one
    /// transaction) when the current view is itself a Favorites/Collection. No-op when the
    /// target is the current source view.
    void dropAssetOnTreeNode(QListWidgetItem* item, const QString& targetNodeId);

    // --- Context menus (assetmanagerwidget_menus.cpp) ---
    // The tree's menus, one per kind of row (onContextMenuRequested picks):
    void showTreeEmptyMenu(const QPoint& globalPos);
    void showFavoritesMenu(const QModelIndex& proxyIndex, const QPoint& globalPos); ///< the Favorites row: New Folder
    void showCollectionMenu(const QModelIndex& proxyIndex, const QPoint& globalPos);
    void showTreeFolderMenu(const QModelIndex& proxyIndex, const QPoint& globalPos);
    // The grid's, one per kind of thing under the cursor (onGridContextMenuRequested picks):
    void showGridFolderMenu(QListWidgetItem* item, const QPoint& globalPos);
    void showGridEmptyMenu(const QPoint& globalPos);
    void showGridAssetMenu(QListWidgetItem* item, const QPoint& globalPos);
    /// The asset menu's folder sub-menus: Add To Favorites Folder, or — for an asset shown in the
    /// Favorites' own list (`inFavorites`) or in the folder `currentCollectionId` — Move To and
    /// Copy To.
    void addCollectionFilingMenus(QMenu* itemMenu, const QString& fullPath, bool inFavorites, int currentCollectionId);
    QMenu* buildAddToCollectionMenu(QWidget* parentMenu, const QString& folderPath);
    /// A QMenu carrying the Asset Manager's context-menu object name (for its QSS).
    QMenu* newContextMenu(QWidget* parent);
    /// The trailing "Manage Asset Folders" / "Refresh" pair every tree menu ends with. A
    /// browser with roots of its own has no folders to manage: its `first` is null, so test it
    /// before comparing it with what QMenu::exec returned (null too, for a dismissed menu).
    QPair<QAction*, QAction*> addManageRefreshActions(QMenu* menu);
    struct ExpandActions {
        QAction* expand = nullptr;
        QAction* expandBranch = nullptr;
        QAction* collapse = nullptr;
    };
    /// Expand / Expand Branch / Collapse entries for a tree row, enabled per its state.
    ExpandActions addExpandCollapseActions(QMenu* menu, const QModelIndex& proxyIndex, bool withBranch);
    /// Runs an Expand/Collapse choice. Returns true if `selected` was one of them.
    bool handleExpandCollapse(QAction* selected, const ExpandActions& actions, const QModelIndex& proxyIndex);
    /// "Find In Library" + "Browse Folder" for something shown outside the plain library tree.
    QPair<QAction*, QAction*> addFindAndBrowseActions(QMenu* menu);
    void expandNodeRecursively(const QModelIndex &proxyIndex);
    void collapseNodeRecursively(const QModelIndex &proxyIndex);

    // --- An asset's file operations and packages (assetmanagerwidget_files.cpp; assetfileops.h, assetpackage.h) ---
    struct FileActions {
        QAction* rename = nullptr;
        QAction* duplicate = nullptr;
        QAction* move = nullptr;
        QAction* exportPackage = nullptr;
        QAction* remove = nullptr;
    };
    /// Rename / Duplicate / Move To Folder / Export Package / Delete for an asset of PoseStudio's
    /// own (a saved material), after a separator; nothing — all null — for any other file. In
    /// the built-in library of an installed copy only Export Package: the rest would write.
    FileActions addFileActions(QMenu* menu, const QString& assetPath);
    /// True — after saying why, under `title` — if `folderPath` lies in the built-in library of
    /// an installed copy, where nothing is to be put (BuiltInLibrary::readOnly).
    bool refuseBuiltInLibrary(const QString& folderPath, const QString& title);
    /// Runs a choice among them. True if `selected` was one.
    bool handleFileAction(QAction* selected, const FileActions& actions, const QString& assetPath);
    /// The DIALOG halves, which the menu entries run: each asks (a name, a folder, a
    /// confirmation), runs the work below, and shows what went wrong.
    void renameAssetFile(const QString& assetPath);
    void duplicateAssetFile(const QString& assetPath);
    void moveAssetFile(const QString& assetPath);
    void deleteAssetFile(const QString& assetPath);
    /// A package of one asset (with its icon and textures) or of a whole folder.
    void exportPackageOf(const QString& path);
    /// A package unpacked into `folderPath`.
    void installPackageInto(const QString& folderPath);
    /// The WORK halves, with no dialog: the store's operation, the Favorites / Collections
    /// filings following the file, the views read again.
    AssetStore::Result renameAssetTo(const QString& assetPath, const QString& name);
    AssetStore::Result duplicateAssetAt(const QString& assetPath);
    AssetStore::Result moveAssetTo(const QString& assetPath, const QString& folder);
    AssetStore::Result deleteAssetAt(const QString& assetPath, bool permanently);
    AssetStore::Result installPackageFrom(const QString& package, const QString& folderPath, bool replaceExisting);
    /// The scripted test's door to the browser's own state (assetmanagerwidget_tree.cpp has the
    /// steps, and why none of them writes the database): true if `words` was one of them. Each
    /// logs what the browser then shows.
    bool runBrowserStep(const QStringList& words);
    /// After files of `folder` changed: reads the grid again — with the whole tree when folders
    /// came or went, else with the hit state of that folder's row and of the rows above it —
    /// and tells the other browser.
    void afterFileOperation(const QString& folder, bool foldersChanged);

protected:
    /// Catches up with what changed while the tab was hidden: a refresh that was asked for
    /// (refreshWhenShown), roots of its own that moved, a Favorites grid another browser edited
    /// — and, the first time, opens a lone root.
    void showEvent(QShowEvent *event) override;
    /// Watches the grid viewport: forwards mouse events to the drag controller first, then
    /// manages the custom tooltip's show/hide grace period.
    bool eventFilter(QObject *watched, QEvent *event) override;
};

#endif // ASSETMANAGERWIDGET_H
