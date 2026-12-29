// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file builtinlibrary.cpp
 * @brief Implementation of BuiltInLibrary. See builtinlibrary.h.
 */

#include "builtinlibrary.h"

#include "constants.h"
#include "pathrules.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace {

using PathRules::cleanedPath; // (how paths are compared: core/pathrules.h)

/// The folder a build's location file names ("" if there is no file, or the folder it names is
/// not there — a build folder copied to another machine falls back to the installed layout).
QString locationFileFolder(const QString& appDir) {
    QFile file(QDir(appDir).filePath(QLatin1String(Constants::BUILTIN_LIBRARY_DIRNAME) + QStringLiteral(".location")));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    // The first line is the path, UTF-8; whatever follows is a note for whoever opens the file.
    const QString line = QString::fromUtf8(file.readLine(4096)).trimmed();
    if (line.isEmpty()) {
        return {};
    }
    const QString folder = cleanedPath(line);
    return QFileInfo(folder).isDir() ? folder : QString();
}

const BuiltInLibrary::Location& location() {
    // Resolved once: the executable's folder and the environment do not change during a run,
    // and the database row, the tree and the HDRI menu must all name the same folder.
    static const BuiltInLibrary::Location found =
        BuiltInLibrary::locate(QCoreApplication::applicationDirPath(), qEnvironmentVariable("POSESTUDIO_BUILTIN_LIBRARY_DIR"));
    return found;
}

} // namespace

BuiltInLibrary::Location BuiltInLibrary::locate(const QString& appDir, const QString& lever) {
    if (!lever.isEmpty()) {
        return {cleanedPath(lever), true};
    }
    if (const QString source = locationFileFolder(appDir); !source.isEmpty()) {
        return {source, true};
    }
    return {cleanedPath(QDir(appDir).filePath(QLatin1String(Constants::BUILTIN_LIBRARY_DIRNAME))), false};
}

QString BuiltInLibrary::root() {
    return location().folder;
}

bool BuiltInLibrary::editable() {
    return location().editable;
}

QString BuiltInLibrary::displayName() {
    return QString::fromUtf8(Constants::BUILTIN_LIBRARY_DIRNAME);
}

QString BuiltInLibrary::hdriDirectory() {
    return QDir(root()).filePath(QLatin1String(Constants::LIBRARY_HDRI_DIRNAME));
}

QString BuiltInLibrary::materialsDirectory() {
    return QDir(root()).filePath(QLatin1String(Constants::LIBRARY_MATERIALS_DIRNAME));
}

QString BuiltInLibrary::backdropDirectory() {
    return QDir(root()).filePath(QLatin1String(Constants::LIBRARY_BACKDROPS_DIRNAME));
}

QString BuiltInLibrary::lutDirectory() {
    return QDir(root()).filePath(QLatin1String(Constants::LIBRARY_LUTS_DIRNAME));
}

bool BuiltInLibrary::isRoot(const QString& path) {
    return !path.isEmpty() && PathRules::samePath(path, root());
}

bool BuiltInLibrary::contains(const QString& path) {
    // (Case-insensitive, as every path comparison of the library browsers is on Windows and
    // macOS; on Linux a folder that differs from the library's only by case is not worth a miss:
    // PathRules.)
    return PathRules::isOrUnder(path, root());
}

bool BuiltInLibrary::readOnly(const QString& path) {
    return !editable() && contains(path);
}
