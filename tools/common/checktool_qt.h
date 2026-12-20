// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file checktool_qt.h
 * @brief checktool.h for the check tools that test Qt code (QtCore): a check named or detailed
 *        by a QString, and the files a check writes, through QFile.
 *
 * The tools of the asset layer (tools/assetdb, assetstore, scriptlink) and the render engine's
 * (tools/rendercheck) exercise code that speaks QString paths, so their checks do too. A folder
 * of the run's own is a QTemporaryDir there (unique, and removed when it goes): the same rule
 * as checktool::TempDir, in Qt's terms.
 *
 * Everything is in namespace checktool beside the std forms, so `using checktool::check;`
 * brings in both.
 */

#ifndef POSESTUDIO_CHECKTOOL_QT_H
#define POSESTUDIO_CHECKTOOL_QT_H

#include "checktool.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>

namespace checktool {

/// One check, named by a QString (printed as UTF-8).
inline bool check(bool ok, const QString& name) {
    const QByteArray text = name.toUtf8();
    return check(ok, std::string_view(text.constData(), static_cast<std::size_t>(text.size())));
}

/// One check with what was measured, as a QString.
inline bool check(bool ok, const char* name, const QString& detail) {
    const QByteArray text = detail.toUtf8();
    return check(ok, std::string_view(name), std::string_view(text.constData(), static_cast<std::size_t>(text.size())));
}

/// One check named by a QString, with what was measured.
inline bool check(bool ok, const QString& name, const QString& detail) {
    const QByteArray text = name.toUtf8();
    const QByteArray measured = detail.toUtf8();
    return check(ok, std::string_view(text.constData(), static_cast<std::size_t>(text.size())),
                 std::string_view(measured.constData(), static_cast<std::size_t>(measured.size())));
}

/// Writes @p bytes as the file @p path, making its folders. Where it cannot, false WITH a FAIL
/// line printed and counted (checktool.h's rule: a setup that failed is a failed run).
inline bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile out(path);
    if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size()) {
        return true;
    }
    check(false, QStringLiteral("the check's own file could be written: ") + path);
    return false;
}

/// The bytes of the file @p path; none where it cannot be opened.
inline QByteArray readFile(const QString& path) {
    QFile in(path);
    return in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray();
}

} // namespace checktool

#endif // POSESTUDIO_CHECKTOOL_QT_H
