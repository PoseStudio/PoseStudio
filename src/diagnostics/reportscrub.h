// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file reportscrub.h
 * @brief WHAT AN ERROR REPORT MAY NOT CARRY, taken out of a text before it leaves the computer.
 *
 * A message or a log line is written for the person at the computer, and names their things: the
 * folder a file lies in (which begins with their account's name), the file itself (which may be
 * a client's, a product's, a person's). A report is read by somebody else. So every text a
 * report carries goes through scrub() first:
 *
 *   - THE APPLICATION'S OWN FOLDER becomes `<app>`, and what follows it is kept (those are
 *     PoseStudio's files: `<app>/shaders/mesh.vert.spv` says which one could not be read);
 *   - EVERY OTHER ABSOLUTE PATH becomes `<path>` and keeps only its file's EXTENSION
 *     (`<path>.fbx`): what kind of file it was is what a developer needs, never where it lay or
 *     what it was called. A path may hold spaces, so everything up to the next quote, line end
 *     or sentence mark is taken for the path: a few words after a path are lost rather than a
 *     folder's name kept;
 *   - THE ACCOUNT'S NAME and THE COMPUTER'S NAME, wherever else they stand, become `<user>` and
 *     `<host>`;
 *   - AN E-MAIL ADDRESS becomes `<email>`.
 *
 * What it cannot know is a bare file name with no folder in front of it: the code that words a
 * message for a report leaves the name out (ErrorReporter's callers pass the file's KIND).
 *
 * fingerprint() is what makes two reports "the same error": the kind, the category and the
 * message with its numbers taken out (and, for a crash, the top of its stack), hashed. The
 * server files reports under it, so a fault a thousand users meet is one row with a count.
 *
 * QtCore only; tested by tools/errors/check_errorreport.cpp (CTest error-report-check).
 */

#ifndef POSESTUDIO_REPORTSCRUB_H
#define POSESTUDIO_REPORTSCRUB_H

#include <QString>
#include <QStringList>

namespace ReportScrub {

/// What is this computer's and this user's. Plain data, so a test can state its own.
struct Rules {
    QString     appDir;    ///< the application's folder (becomes `<app>`); "" for none
    QStringList userNames; ///< the account's name(s): the login name, the home folder's name
    QString     hostName;  ///< the computer's name
};

/// The rules of the running process (QCoreApplication must exist).
Rules systemRules();

/// @p text with everything of Rules, every absolute path and every e-mail address taken out.
QString scrub(const QString& text, const Rules& rules);

/// A message as two occurrences of one error share it: lower case, every number and every
/// hexadecimal value a `#`, white space single. (Of a text that is scrubbed already.)
QString normalized(const QString& message);

/// Sixteen hexadecimal digits that are the same for the same error. @p frames: a crash's stack,
/// the innermost first (the first few count: a frame of PoseStudio's own or of its Qt by its
/// offset, a frame of the system's or a driver's by its module's name alone, since those
/// files differ from one computer to the next); empty otherwise.
QString fingerprint(const QString& kind, const QString& category, const QString& message,
                    const QStringList& frames = QStringList());

} // namespace ReportScrub

#endif // POSESTUDIO_REPORTSCRUB_H
