// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figurecontentroots.h
 * @brief The figure CONTENT FOLDERS the user has pointed PoseStudio at — the one reader and the
 *        one writer of that preference.
 *
 * A native figure (`.duf` / `.dsf`) names its geometry, morphs, skin weights and textures by
 * root-relative reference ("/data/…", "/Runtime/…"): a path under a CONTENT ROOT, a folder that
 * directly contains "data". The importer finds that root by walking up from the imported file —
 * which fails for a presets-only folder whose "data" library lives elsewhere. For that case the
 * import's "Locate Content Folder…" prompt stores the folder the user picks
 * (Constants::PREF_FIGURE_CONTENT_ROOTS, one folder per line), and every later import, script
 * link and shader-preset lookup also looks under it.
 *
 * Three places read that preference, each splitting the stored text its own way (one kept only
 * the folders that still exist, two did not; one compared case-insensitively) — until the
 * refactoring round of 2026-12-01 put the rule here:
 *
 *  - a stored line is TRIMMED; an empty one is nothing;
 *  - configured() lists the folders that EXIST, each once (see sameFolder), in the stored order;
 *  - add() appends a folder unless it is there already.
 *
 * QtCore only (the preference goes through PreferencesManager: GUI thread, like every use of it).
 * It lives in core/ beside LibraryPaths because both the viewport (the figure import, the shader
 * and material presets) and the Asset Manager (script links) ask.
 */

#ifndef FIGURECONTENTROOTS_H
#define FIGURECONTENTROOTS_H

#include <QString>
#include <QStringList>

#include <string>
#include <vector>

namespace FigureContentRoots {

/// True when @p a and @p b name the same folder: compared as QDir::cleanPath spells them
/// (separators, "..", a trailing slash) and WITHOUT case, on every system — the rule the stored
/// list has always been de-duplicated by. (On a case-sensitive file system two folders that
/// differ only by case count as one here: a second such content folder cannot be added. A
/// duplicate that slips through costs every unresolved reference a second walk of the same
/// tree, which is the more likely trouble.)
bool sameFolder(const QString& a, const QString& b);

/// The configured content folders that exist, cleaned (forward slashes), each once, in the
/// order they were added. Empty when none was ever located.
QStringList configured();

/// Remembers @p dir as a content folder (cleaned). Returns false — and stores nothing — when
/// @p dir is empty or already among the stored folders.
bool add(const QString& dir);

/// THE CONTENT ROOTS A PRESET FILE AT @p path IS RESOLVED UNDER (a shader or material preset
/// names its maps and its shader definitions "/Runtime/…", "/data/…": relative to a root), in
/// the order they are tried: the library the file lies in — the nearest folder above it that
/// holds a "Runtime" or a "data" folder — then the configured content folders, then the
/// registered asset libraries; each once, cleaned, as UTF-8 for the Qt-free readers.
std::vector<std::string> forFile(const QString& path);

} // namespace FigureContentRoots

#endif // FIGURECONTENTROOTS_H
