// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#include "reportscrub.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSysInfo>

namespace ReportScrub {

namespace {

/// Where an absolute path begins: a Windows drive (`C:\`, `C:/`), a network share (`\\server\`),
/// or a POSIX path of two folders or more (`/home/x/`) that is not part of a web address or of a
/// path already replaced (`<app>/shaders/…`).
const QRegularExpression& pathStart() {
    static const QRegularExpression expression(QStringLiteral(
        R"((?<![A-Za-z0-9])[A-Za-z]:[\\/](?![\\/])|\\\\[^\\/\s"'<>|]+[\\/]|(?<![\w<>.:/~\\-])~?/[^/\s"'<>|:]+/)"));
    return expression;
}

/// Where the text that may still be the path ends: a quote, a line end, a character no file name
/// holds, or a sentence mark followed by a space.
qsizetype pathRunEnd(const QString& text, qsizetype from) {
    for (qsizetype i = from; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == u'"' || c == u'\'' || c == u'<' || c == u'>' || c == u'|' || c == u'*' || c == u'?' || c == u'\n' ||
            c == u'\r' || c == u'\t' || c == u'`') {
            return i;
        }
        if ((c == u':' || c == u',' || c == u';') && (i + 1 >= text.size() || text.at(i + 1).isSpace())) {
            return i;
        }
    }
    return text.size();
}

/// A path's replacement: `<path>` with its file's extension, and how much of @p run it stands
/// for (the path may end before the run does: "C:\a\b.fbx could not be read").
QString pathReplacement(const QString& run, qsizetype* consumed) {
    *consumed = run.size();
    qsizetype lastSeparator = -1;
    for (qsizetype i = 0; i < run.size(); ++i) {
        if (run.at(i) == u'\\' || run.at(i) == u'/') {
            lastSeparator = i;
        }
    }
    // The extension is looked for in the path's last part: the last ".xyz" there that is not
    // followed by a letter or a digit.
    static const QRegularExpression extension(QStringLiteral(R"(\.([A-Za-z0-9]{1,8})(?![A-Za-z0-9]))"));
    QRegularExpressionMatch         last;
    auto                            matches = extension.globalMatch(run, lastSeparator + 1);
    while (matches.hasNext()) {
        last = matches.next();
    }
    if (!last.hasMatch()) {
        return QStringLiteral("<path>");
    }
    *consumed = last.capturedEnd(0);
    return QStringLiteral("<path>.") + last.captured(1).toLower();
}

QString withoutAppDir(const QString& text, const QString& appDir) {
    if (appDir.size() < 4) {
        return text;
    }
    // As the folder is written either way round, in any case (Windows spells a drive both ways).
    QString out = text;
    for (const QString& spelling : {QDir::toNativeSeparators(appDir), QDir::fromNativeSeparators(appDir)}) {
        qsizetype at = 0;
        while ((at = out.indexOf(spelling, at, Qt::CaseInsensitive)) >= 0) {
            out.replace(at, spelling.size(), QStringLiteral("<app>"));
            at += 5;
        }
    }
    return out;
}

QString withoutName(const QString& text, const QString& name, const QString& replacement) {
    if (name.size() < 3) {
        return text; // "a", "pc": too short to tell from a word
    }
    const QRegularExpression expression(QStringLiteral("(?<![A-Za-z0-9])") + QRegularExpression::escape(name) +
                                            QStringLiteral("(?![A-Za-z0-9])"),
                                        QRegularExpression::CaseInsensitiveOption);
    QString out = text;
    out.replace(expression, replacement);
    return out;
}

} // namespace

Rules systemRules() {
    Rules rules;
    if (QCoreApplication::instance() != nullptr) {
        rules.appDir = QDir::cleanPath(QCoreApplication::applicationDirPath());
    }
    const QString login = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"));
    if (!login.isEmpty()) {
        rules.userNames << login;
    }
    const QString home = QFileInfo(QDir::homePath()).fileName();
    if (!home.isEmpty() && !rules.userNames.contains(home, Qt::CaseInsensitive)) {
        rules.userNames << home;
    }
    rules.hostName = QSysInfo::machineHostName();
    return rules;
}

QString scrub(const QString& text, const Rules& rules) {
    if (text.isEmpty()) {
        return text;
    }
    QString in = withoutAppDir(text, rules.appDir);

    // Every other absolute path.
    QString   out;
    qsizetype from = 0;
    out.reserve(in.size());
    while (from < in.size()) {
        const QRegularExpressionMatch match = pathStart().match(in, from);
        if (!match.hasMatch()) {
            break;
        }
        const qsizetype start = match.capturedStart(0);
        const qsizetype end = pathRunEnd(in, start + 2);
        qsizetype       consumed = 0;
        const QString   replacement = pathReplacement(in.mid(start, end - start), &consumed);
        out += in.mid(from, start - from);
        out += replacement;
        from = start + qMax<qsizetype>(consumed, 1);
    }
    out += in.mid(from);

    for (const QString& name : rules.userNames) {
        out = withoutName(out, name, QStringLiteral("<user>"));
    }
    out = withoutName(out, rules.hostName, QStringLiteral("<host>"));

    static const QRegularExpression email(QStringLiteral(R"([A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,})"));
    out.replace(email, QStringLiteral("<email>"));
    return out;
}

QString normalized(const QString& message) {
    QString out = message.toLower();
    static const QRegularExpression hex(QStringLiteral(R"(0x[0-9a-f]+)"));
    static const QRegularExpression number(QStringLiteral(R"([0-9]+(?:[.,][0-9]+)*)"));
    static const QRegularExpression space(QStringLiteral(R"(\s+)"));
    out.replace(hex, QStringLiteral("#"));
    out.replace(number, QStringLiteral("#"));
    out.replace(space, QStringLiteral(" "));
    return out.trimmed().left(400);
}

/// A stack frame as the fingerprint counts it. A frame is `Module+0xoffset`, and an offset means
/// the same place only in a module that is the same file on every computer: PoseStudio's own
/// and the Qt it ships with (the same for one version of PoseStudio, which a crash's category
/// carries). The system's libraries and a graphics driver's differ from one computer to the
/// next, so the same crash would be a problem of its own on every Windows build: of those the
/// module's NAME counts and the offset does not.
static QString countedFrame(const QString& frame) {
    const qsizetype plus = frame.lastIndexOf(QLatin1String("+0x"));
    if (plus <= 0) {
        return frame;
    }
    const QString module = frame.left(plus).toLower();
    const bool    shipped = module.startsWith(QLatin1String("posestudio")) || module.startsWith(QLatin1String("qt6")) ||
                         module.startsWith(QLatin1String("libqt6"));
    return shipped ? frame : module;
}

QString fingerprint(const QString& kind, const QString& category, const QString& message, const QStringList& frames) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(kind.toUtf8());
    hash.addData("|");
    hash.addData(category.toLower().toUtf8());
    hash.addData("|");
    hash.addData(normalized(message).toUtf8());
    // A crash is told by where it happened: the first frames (the rest is how it was reached,
    // which differs from one way of getting there to the next).
    const qsizetype counted = qMin<qsizetype>(frames.size(), 6);
    for (qsizetype i = 0; i < counted; ++i) {
        hash.addData("|");
        hash.addData(countedFrame(frames.at(i)).toUtf8());
    }
    return QString::fromLatin1(hash.result().toHex().left(16));
}

} // namespace ReportScrub
