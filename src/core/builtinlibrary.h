// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file builtinlibrary.h
 * @brief Where the built-in asset library is: the stock content that ships with PoseStudio.
 *
 * PoseStudio keeps content in two kinds of place, by who owns it:
 *
 * - THE BUILT-IN LIBRARY ("Built-In", Constants::BUILTIN_LIBRARY_DIRNAME) is PoseStudio's
 *   own: one folder with a folder per kind of asset —
 *
 *       Reflex      the base figures (Reflex is PoseStudio's base character)
 *       Materials   the stock materials
 *       HDRIs       the stock lighting environments (HDRIs/<source>/<category>/…)
 *
 *   It is installed WITH the application — "<app>/Built-In", beside the executable —
 *   so an update replaces it and an uninstall removes it, and the application treats it as
 *   read-only. In the source tree the same content is the folder resources/assets (a
 *   developer's name for it; committed like any other source).
 * - THE USER'S LIBRARY ("My PoseStudio Library", core/librarypaths.h) is the user's: in their
 *   Documents, never written by an installer, never touched by an update.
 *
 * Both have the same shape (Materials/, HDRIs/, ...), and the readers that list content — the
 * Environment tab's HDRI menu, the Materials Library tab — read the built-in library first and
 * the user's after it.
 *
 * WHERE THE FOLDER IS, in the order root() looks:
 *
 *   1. POSESTUDIO_BUILTIN_LIBRARY_DIR=<folder>: a developer lever, for a run.
 *   2. The folder named by "<appDir>/Built-In.location" — a one-line text file a
 *      BUILD writes beside the executable (CMakeLists.txt), naming the source tree's
 *      resources/assets. So a developer's build browses the project's own stock folder
 *      directly: what is put there is in the application at once, nothing is copied, and
 *      nothing saved into the library from the running application can be lost to a build.
 *      The file is not part of a package.
 *   3. "<appDir>/Built-In": an installed or portable copy (the release workflow
 *      copies resources/assets there).
 *
 * In cases 1 and 2 the library is the developer's working folder and is EDITABLE: the library
 * browsers offer their file operations in it, which is how stock content is organized (a
 * material renamed or moved with its textures). In case 3 it is read-only to the application.
 *
 * Whatever folder it is read from, it is CALLED by its one name (displayName): the source
 * tree's "assets" is never shown.
 *
 * QtCore only: no database, no widgets (core/database.cpp registers the folder as the built-in
 * row of AssetLibraries at every launch).
 */

#ifndef BUILTINLIBRARY_H
#define BUILTINLIBRARY_H

#include <QString>

namespace BuiltInLibrary {

/// Where the library is for an executable in @p appDir, and whether that is a developer's
/// working folder: the rule of the file comment as a pure function of its inputs (@p lever is
/// POSESTUDIO_BUILTIN_LIBRARY_DIR's value, "" when it is not set). What root() and editable()
/// answer from, once per run — and what the check tool runs on folders of its own.
struct Location {
    QString folder;           ///< Clean, forward slashes. Never empty.
    bool    editable = false; ///< The lever's folder, or a build's location file's.
};
Location locate(const QString& appDir, const QString& lever);

/// The built-in library's folder (see the file comment for where it is looked for). Never
/// empty; the folder may not exist (a copy that came without it). Resolved once per run.
QString root();

/// True when root() is a developer's source folder (the lever, or a build's location file):
/// the application may write into it. False for an installed copy.
bool editable();

/// What the library is called in the application: Constants::BUILTIN_LIBRARY_DIRNAME, the name
/// of the folder it is installed as — also when it is read from a folder of another name (the
/// source tree's "assets", a lever's).
QString displayName();

/// The stock lighting environments: <root>/HDRIs (Constants::LIBRARY_HDRI_DIRNAME). A pure
/// path, which may not exist. Its first level names where the panoramas come from
/// (HDRIs/Poly Haven/<Category>/...), which the HDRI menu shows in each heading.
QString hdriDirectory();

/// The stock materials: <root>/Materials. A pure path, which may not exist.
QString materialsDirectory();

/// The stock image backdrops: <root>/Backdrops (Constants::LIBRARY_BACKDROPS_DIRNAME). A pure
/// path, which may not exist. Its first level names where the pictures come from
/// (Backdrops/Wikimedia Commons/<Category>/...), as the Asset Manager's tree shows it.
QString backdropDirectory();

/// The stock color LUTs: <root>/LUTs (Constants::LIBRARY_LUTS_DIRNAME). A pure path, which may
/// not exist. Its first level names where the tables come from (LUTs/PoseStudio/...).
QString lutDirectory();

/// True if @p path is the built-in library's folder itself (any case, either separator).
bool isRoot(const QString& path);

/// True if @p path is the built-in library's folder or lies under it.
bool contains(const QString& path);

/// True if @p path is in the built-in library and the library is not editable(): a place the
/// application's own file operations (rename, move, delete, install a package) leave alone.
bool readOnly(const QString& path);

} // namespace BuiltInLibrary

#endif // BUILTINLIBRARY_H
