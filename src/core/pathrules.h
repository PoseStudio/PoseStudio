// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file pathrules.h
 * @brief HOW THE CORE COMPARES TWO PATHS: one definition of "the same path" and "is or lies
 *        under" for the core's questions about where a folder is — which library a folder
 *        belongs to, whether a path is in the built-in library, whether an asset folder is
 *        registered already. QtCore only, header only.
 *
 * A path reaches the application spelled many ways: with either separator (a path typed into a
 * dialog on Windows, one read from a file written on another system), with a trailing separator,
 * with "." and ".." segments, and — on Windows and macOS, where the file system does not tell
 * case apart — in any case. Comparing two of them as strings is wrong for all of those. The
 * rule, said once:
 *
 *   - a path is first brought to its CLEAN form: forward slashes, no "." / ".." segments, no
 *     trailing separator (cleanedPath);
 *   - two clean paths are the same path when they are equal WITHOUT REGARD TO CASE (samePath);
 *   - a path "is or lies under" a root when it is the same path as the root, or begins with the
 *     root followed by a separator (isOrUnder) — so "D:/Library2/x" is not under "D:/Library".
 *
 * Case is ignored on every platform, deliberately: these are questions of BELONGING (is this
 * the library's folder, is this path inside the built-in library), and on Linux two folders
 * that differ only by case are not worth a miss there (a library registered as ".../Assets"
 * must still own a file reported under ".../assets"). The Asset Manager's own module answers
 * another question — which FILE is this, when listing, filing and moving assets — and keeps a
 * case policy of its own for it (assets/assetpaths.h: case counts where the file system
 * tells it apart). The two are not to be folded into one without deciding that.
 *
 * Nothing here touches the disk: these are rules about the STRINGS. Whether two different
 * strings name one file through a link or a junction is not asked.
 */

#ifndef PATHRULES_H
#define PATHRULES_H

#include <QDir>
#include <QString>

namespace PathRules {

/// @p path in its clean form: forward slashes, no "." / ".." segments, no trailing separator
/// ("" stays ""). What a path is stored and compared as.
inline QString cleanedPath(const QString& path) {
    return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

/// True when @p a and @p b name the same place: equal in their clean forms, any case.
inline bool samePath(const QString& a, const QString& b) {
    return cleanedPath(a).compare(cleanedPath(b), Qt::CaseInsensitive) == 0;
}

/// True when @p path is @p root or lies under it (any case, either separator). False when
/// either is empty.
inline bool isOrUnder(const QString& path, const QString& root) {
    const QString wanted = cleanedPath(path);
    const QString base = cleanedPath(root);
    if (wanted.isEmpty() || base.isEmpty()) {
        return false;
    }
    // (A root that is itself a drive's or the file system's root already ends in a separator.)
    const QString prefix = base.endsWith(QLatin1Char('/')) ? base : base + QLatin1Char('/');
    return wanted.compare(base, Qt::CaseInsensitive) == 0 || wanted.startsWith(prefix, Qt::CaseInsensitive);
}

} // namespace PathRules

#endif // PATHRULES_H
