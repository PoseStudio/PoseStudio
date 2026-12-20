// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file importdigest.h
 * @brief The import check's --digest mode: what a REAL file imports as, printed in full.
 *
 *     PoseStudioImportCheck --digest <file> [<file> ...]
 *
 * Every mesh (counts, bounds, a hash of its vertices and of its indices, every material value and
 * texture source), every bone, the reader's summary and its notes; for a splat scene the counts,
 * the bounds and a hash of each array, as read and as turned over. Two builds' digests of one
 * file compare with a plain diff — how a change to a reader is shown to leave real files alone
 * (the refactoring round of 2026-12-01 was proven on seventy files that way). The digest is what
 * the READER returns: before the rig standard's conformer, the texture decode and the bakes,
 * which are the application's.
 */

#ifndef IMPORTCHECK_IMPORTDIGEST_H
#define IMPORTCHECK_IMPORTDIGEST_H

#include <string>

namespace importcheck {

/// Reads @p path through the reader its extension names and prints everything that came out.
/// Returns false (the message printed) for a file the reader refuses.
bool digest(const std::string& path);

} // namespace importcheck

#endif // IMPORTCHECK_IMPORTDIGEST_H
