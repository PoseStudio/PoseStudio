// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file librarypaths.h
 * @brief Resolves per-user content locations rooted in the user's own asset library, and the
 *        lists that read the built-in library and the user's together.
 *
 * The "My PoseStudio Library" folder is the writable, user-visible home for content the user is
 * expected to browse and extend by hand — unlike QStandardPaths::AppDataLocation, which hides
 * internal state (the database). It is an ordinary asset library: registered in the AssetLibraries
 * table and browsable in the Asset Manager. initializeDatabase() creates it in Documents once on a
 * fresh install; a user who already has a library folder by that name (registered from anywhere on
 * disk) keeps theirs, and that one is resolved here. HDRI environment panoramas live in its HDRIs/
 * subfolder — the folder the Environment panel lists and where users drop their own .hdr files —
 * and materials in its Materials/ subfolder, the folder the Materials Library tab browses.
 *
 * THE STOCK CONTENT IS NOT HERE. What ships with PoseStudio — the stock panoramas and materials —
 * lies in the built-in library, installed with the application (core/builtinlibrary.h), which
 * has the same HDRIs/ and Materials/ folders. The two lists a user sees are of both, the built-in
 * library first: hdriEntries() (the Environment tab's menu) and materialsLibraryRoots() (the
 * Materials Library tab). Everything the application WRITES for the user goes to the user's.
 * (The built-in library's panoramas lie one level deeper, under the name of where they come
 * from — HDRIs/Poly Haven/<Category>/ — which the menu shows in their headings.)
 *
 * Cost model: the library root is looked up in the database ONCE and cached (see
 * invalidateCache); every other function is pure path arithmetic or a directory scan, and the
 * filesystem writes (creating HDRIs/ and Materials/) are explicit — ensureHdriDirectory(),
 * ensureMaterialsDirectory(), each saying WHEN it may create (Create) — rather than a side
 * effect of every lookup. The panorama scan returns each file's category and display name
 * precomputed, so callers never re-derive them.
 */

#ifndef LIBRARYPATHS_H
#define LIBRARYPATHS_H

#include <QList>
#include <QString>
#include <QStringList>

namespace LibraryPaths {

/// The user's "My PoseStudio Library" root: the first *enabled, non-built-in* asset library whose
/// folder name matches Constants::USER_LIBRARY_DIRNAME; else the default Documents location
/// (whether or not it exists on disk yet). Never returns an empty string. Requires the application
/// database to be open (main.cpp opens it before any widget is constructed). Cached after the
/// first call — see invalidateCache().
QString userLibraryRoot();

/// Forgets the cached library root so the next userLibraryRoot() re-reads the AssetLibraries
/// table — otherwise a "My PoseStudio Library" registered mid-session isn't seen until the next
/// launch. The AssetLibraries repository calls it whenever a library is added or removed
/// (core/assetlibraries.cpp, the table's one writer), so its callers need not.
void invalidateCache();

/// The HDRI environments folder inside the user library: <root>/HDRIs
/// (Constants::LIBRARY_HDRI_DIRNAME) — or the folder of that name the library already has, in
/// whatever case; or, in a library with no such folder, the one it has under the EARLIER name
/// (Constants::LIBRARY_HDRI_LEGACY_DIRNAME, any case: "hdri" as it was created up to 0.4.4,
/// "HDRI" after it), which is never renamed. A path that may not exist yet;
/// ensureHdriDirectory() creates it. A panorama (.hdr or .exr) in this folder
/// appears in the Environment panel's HDRI menu; a same-basename image file (any common format,
/// e.g. .jpg — the stock previews) becomes its menu thumbnail. Users may categorize panoramas into
/// subfolders — each subfolder becomes a heading in the HDRI menu.
QString hdriDirectory();

/// Every panorama folder the user library has: hdriDirectory(), and after it the folder of the
/// earlier name where the library has BOTH — what the HDRI menu reads, so nothing a user keeps
/// in the older folder drops out of the menu when a new one appears beside it.
QStringList hdriDirectories();

/// When an ensure…Directory() call may make the folder.
///
/// userLibraryRoot() never answers "none": for a user who renamed or removed "My PoseStudio
/// Library" on purpose it falls back to the Documents default, which is then NOT THERE. A call
/// that runs by itself at every start must not bring that folder back (the database bootstrap
/// creates the library once, on the first launch, and never again); a call the user made — Save
/// Material, Open HDRI Folder… — may.
enum class Create {
    Always,          ///< The user asked for this folder: make it, and the library above it if need be.
    IfLibraryExists, ///< A startup courtesy: only inside a user library whose root folder is there.
};

/// hdriDirectory(), created on disk if it is missing (see Create), so "drop files here" has a
/// target. Called from the startup path (the HDRI selector's constructor, which should pass
/// Create::IfLibraryExists) and the "Open HDRI Folder…" link — deliberately not from every
/// lookup, which used to cost a filesystem write per call.
QString ensureHdriDirectory(Create when = Create::Always);

/// The image backdrops folder inside the user library: <root>/Backdrops
/// (Constants::LIBRARY_BACKDROPS_DIRNAME) — or the folder of that name the library already has, in
/// whatever case. A path that may not exist yet (the first launch makes it, database.cpp). A picture
/// in it is listed by backdropEntries() after the built-in library's, and is a backdrop asset in
/// the library browsers (a double-click sets it).
QString backdropDirectory();

/// The materials folder inside the user library (<root>/Materials — or the folder of that name
/// the library already has, in whatever case, as hdriDirectory() does): where a saved material
/// goes, and one of the folders the Materials Library tab browses (materialsLibraryRoots) — a
/// path which may not exist yet; ensureMaterialsDirectory() creates it. Subfolders are the
/// library's categories. A developer lever, POSESTUDIO_MATERIALS_DIR=<folder>, names another
/// folder for a run (how the tab is looked at with test content, without touching the user's own
/// library).
QString materialsDirectory();

/// materialsDirectory(), created on disk if it is missing (see Create), so "put materials here"
/// has a target: what the Materials tab's Save starts in (Create::Always, the default: the user
/// asked), and what materialsLibraryRoots() calls at every start (Create::IfLibraryExists: an
/// install that predates the folder gets it the first time the tab is built, a user without the
/// library does not get the library back). The developer lever's folder is always made.
QString ensureMaterialsDirectory(Create when = Create::Always);

/// The folders the Materials Library tab browses, in the order its tree lists them: the built-in
/// library's stock materials (BuiltInLibrary::materialsDirectory, when the folder is there), then
/// the user's own (created if it is missing from a user library that is there; left out while
/// there is no such folder). Under the POSESTUDIO_MATERIALS_DIR lever, that one folder alone.
QStringList materialsLibraryRoots();

/// What the Materials Library tab calls one of materialsLibraryRoots(): the name of the LIBRARY
/// the folder is the Materials folder of — the built-in library's name
/// (BuiltInLibrary::displayName, "Built-In") and the user library's folder name ("My PoseStudio
/// Library") — since two roots both named "Materials" would say nothing. Any other
/// folder (the lever's) goes by its own name.
QString materialsRootLabel(const QString& root);

/// The library a folder belongs to: the outermost registered asset library (or the materials
/// folder, where the developer lever points it elsewhere) that @p folder is or lies under; ""
/// for a folder outside every library. What a saved asset's textures are searched under when
/// they are not where the asset says (assets/assetstore.h).
QString libraryRootOf(const QString& folder);

/// One panorama in the HDRI menu, with everything the menu shows precomputed.
struct HdriEntry {
    QString path;     ///< Absolute file path (.hdr or .exr)
    QString category; ///< Its folder relative to the panorama folder ("" = uncategorized root
                      ///< file; a nested subfolder reads "Poly Haven/Studios")
    QString name;     ///< Basename without extension — the menu text and the thumbnail-pairing key
};

/// Every panorama (.hdr/.exr) under the given hdri folders, each searched recursively so
/// subfolder-categorized collections are found, as ONE list in display order: uncategorized root
/// files first, then each subfolder (= category) alphabetically, files alphabetical within. The
/// same category in two folders is one category. A file of a LATER folder that an earlier one
/// already has — the same category, the same file name and the same size — is left out: it is a
/// copy (an installer up to 0.4.4 put the stock panoramas into the user's library, where they
/// stay; they now ship in the built-in one too, and each should be listed once). "The same
/// category" also when the earlier folder has it one level deeper: the built-in library files
/// its panoramas under where they come from ("Poly Haven/Studios/X.hdr"), and the user's old
/// copy of that file is "Studios/X.hdr".
QList<HdriEntry> hdriEntriesIn(const QStringList& hdriFolders);

/// The Environment panel's HDRI menu: hdriEntriesIn() over the built-in library's stock panoramas
/// (BuiltInLibrary::hdriDirectory) and then the user's own (hdriDirectories) — the exact order
/// the menu renders, with a heading per category.
QList<HdriEntry> hdriEntries();

/// The panorama of hdriEntries() with this file name ("Studio Small 09.hdr", case-insensitive),
/// "" if there is none. How a panorama a project names by a path that is no longer there is
/// found again (the stock set moved from the user's library into the built-in one after 0.4.4).
QString hdriNamed(const QString& fileName);

/// Every backdrop picture (ImportFormats::backdropImageExtensions) under the built-in library's
/// Backdrops folder and then the user's own, in the order and with the categories hdriEntriesIn()
/// gives panoramas (the same rules: categories by folder, a copy in the later folder left out).
/// (The Environment tab's thumbnail menu until 2026-12-13; read now by backdropNamed().)
QList<HdriEntry> backdropEntries();

/// The picture of backdropEntries() with this file name (case-insensitive), "" if there is none:
/// how a backdrop a project names by a path that is no longer there is found again.
QString backdropNamed(const QString& fileName);

/// The color LUT folder inside the user library: <root>/LUTs (Constants::LIBRARY_LUTS_DIRNAME) —
/// or the folder of that name the library already has, in whatever case. A path that may not
/// exist yet: ensureLutDirectory() makes it (the Post Processing tab's Import LUT… copies a table
/// there).
QString lutDirectory();
QString ensureLutDirectory(Create when = Create::Always);

/// Every color LUT (a ".cube" file) under the built-in library's LUTs folder and then the
/// user's own, in the order and with the categories hdriEntriesIn() gives panoramas (the same
/// rules: categories by folder, a copy in the later folder left out). What the Post Processing
/// tab's Color LUT list shows.
QList<HdriEntry> lutEntries();

/// The table of lutEntries() with this file name (case-insensitive), "" if there is none: how a
/// LUT a project names by a path that is no longer there is found again.
QString lutNamed(const QString& fileName);

/// The startup/default panorama. An explicit override next to the executable wins — <appDir>/
/// environment.hdr, then environment.exr (a developer/packaging lever for forcing one specific
/// environment, checked before the libraries) — else the stock panorama by name wherever it
/// lies, else the first of hdriEntries(); empty when there are no panoramas at all (the
/// viewport then keeps its procedural studio environment). Shared by the viewport's startup
/// environment load and the Environment panel's initial selection, so the button text can't
/// disagree with what the viewport loaded.
QString defaultHdri();

} // namespace LibraryPaths

#endif // LIBRARYPATHS_H
