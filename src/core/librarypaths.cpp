// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file librarypaths.cpp
 * @brief Implementation of LibraryPaths. See librarypaths.h.
 */

#include "librarypaths.h"

#include "assetlibraries.h"
#include "builtinlibrary.h"
#include "constants.h"
#include "hiddennames.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QStandardPaths>

#include <algorithm>
#include <initializer_list>
#include <utility>
#include <vector>

namespace {

// The stock panorama preferred as the startup default whenever it exists (wherever it lies —
// the built-in library or the user's, root or any category subfolder). Matched by basename,
// extension-agnostic, so either a .hdr or an .exr of the stock set satisfies it.
constexpr const char* kStockHdri = "Studio Small 09";

QString cleaned(const QString& path) {
    return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

bool samePath(const QString& a, const QString& b) {
    return cleaned(a).compare(cleaned(b), Qt::CaseInsensitive) == 0;
}

// The library root, resolved once from the database. Empty = not resolved yet (the root itself
// is never empty — see userLibraryRoot).
QString g_cachedRoot;

} // namespace

QString LibraryPaths::userLibraryRoot() {
    if (!g_cachedRoot.isEmpty()) {
        return g_cachedRoot;
    }
    // Prefer a library the user has registered (wherever on disk they keep it) so their existing
    // "My PoseStudio Library" is honoured; the Documents default is the fresh-install fallback and
    // matches the folder initializeDatabase() creates on first launch.
    QString root;
    const QList<AssetLibraries::Library> libraries = AssetLibraries::enabled();
    for (const AssetLibraries::Library& lib : libraries) {
        if (lib.builtIn) {
            continue;
        }
        if (QDir(lib.path).dirName().compare(QLatin1String(Constants::USER_LIBRARY_DIRNAME),
                                             Qt::CaseInsensitive) == 0) {
            root = lib.path;
            break;
        }
    }
    if (root.isEmpty()) {
        root = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                   .filePath(QLatin1String(Constants::USER_LIBRARY_DIRNAME));
    }
    g_cachedRoot = root;
    return root;
}

void LibraryPaths::invalidateCache() {
    g_cachedRoot.clear();
}

QString LibraryPaths::hdriDirectory() {
    // "HDRI" — or the folder of that name the library already has, in whatever case: it was
    // created as "hdri" up to 0.4.4, and on a file system that tells the two apart a library
    // from then must keep reading its own folder (elsewhere they are one folder anyway).
    // (Asked of the folder's own listing, so the path is spelled as the folder is on disk — on
    // Windows "HDRI" would "exist" for a folder named "hdri" too, and name it in the wrong case.)
    const QDir        root(userLibraryRoot());
    const QString     wanted = QLatin1String(Constants::LIBRARY_HDRI_DIRNAME);
    const QStringList folders = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (!folders.contains(wanted)) {
        for (const QString& name : folders) {
            if (name.compare(wanted, Qt::CaseInsensitive) == 0) {
                return root.filePath(name);
            }
        }
    }
    return root.filePath(wanted);
}

QString LibraryPaths::ensureHdriDirectory() {
    const QString dir = hdriDirectory();
    QDir().mkpath(dir);
    return dir;
}

QString LibraryPaths::materialsDirectory() {
    if (const QString lever = qEnvironmentVariable("POSESTUDIO_MATERIALS_DIR"); !lever.isEmpty()) {
        return QDir::cleanPath(QDir::fromNativeSeparators(lever));
    }
    return QDir(userLibraryRoot()).filePath(QLatin1String(Constants::LIBRARY_MATERIALS_DIRNAME));
}

QString LibraryPaths::ensureMaterialsDirectory() {
    const QString dir = materialsDirectory();
    QDir().mkpath(dir);
    return dir;
}

QStringList LibraryPaths::materialsLibraryRoots() {
    const QString own = ensureMaterialsDirectory();
    if (qEnvironmentVariableIsSet("POSESTUDIO_MATERIALS_DIR")) {
        return {own}; // the lever: that folder, and nothing beside it
    }
    // The built-in library first, as in the Asset Manager's tree. A copy that came without stock
    // materials (its folder is not there) has the user's alone.
    QStringList   roots;
    const QString stock = BuiltInLibrary::materialsDirectory();
    if (QFileInfo(stock).isDir() && !samePath(stock, own)) {
        roots.append(stock);
    }
    roots.append(own);
    return roots;
}

QString LibraryPaths::materialsRootLabel(const QString& root) {
    if (samePath(root, BuiltInLibrary::materialsDirectory())) {
        return BuiltInLibrary::displayName(); // (also when it is read from the source tree's "assets")
    }
    const QFileInfo info(cleaned(root));
    const bool      ofUserLibrary = !qEnvironmentVariableIsSet("POSESTUDIO_MATERIALS_DIR") && samePath(root, materialsDirectory());
    const QString   name = ofUserLibrary ? QDir(info.absolutePath()).dirName() : info.fileName();
    return name.isEmpty() ? QDir::toNativeSeparators(info.absoluteFilePath()) : name;
}

QString LibraryPaths::libraryRootOf(const QString& folder) {
    const QString wanted = QDir::cleanPath(QDir::fromNativeSeparators(folder));
    QStringList   roots = AssetLibraries::enabledPaths();
    roots.append(materialsDirectory());
    QString best;
    for (const QString& candidate : std::as_const(roots)) {
        const QString root = QDir::cleanPath(QDir::fromNativeSeparators(candidate));
        if (root.isEmpty()) {
            continue;
        }
        const QString prefix = root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/');
        const bool    holds = wanted.compare(root, Qt::CaseInsensitive) == 0 || wanted.startsWith(prefix, Qt::CaseInsensitive);
        // (The OUTERMOST: a search by file name should see the whole library.)
        if (holds && (best.isEmpty() || root.size() < best.size())) {
            best = root;
        }
    }
    return best;
}

QList<LibraryPaths::HdriEntry> LibraryPaths::hdriEntriesIn(const QStringList& hdriFolders) {
    // The sort key is the file name WITH its extension (how the flat folder listed before
    // categorization existed), which the entry doesn't otherwise carry — so keep it beside the
    // entry for the sort instead of re-deriving it per comparison.
    struct Scanned {
        HdriEntry entry;
        QString   fileName;
    };
    std::vector<Scanned> scanned;

    // What the folders before the one being read hold: place in the menu (category/file name,
    // lower case) -> size. A later folder's file with the same place and size is a copy.
    QHash<QString, qint64> listed;
    QStringList            folders; // (the same folder named twice is read once)

    for (const QString& folder : hdriFolders) {
        const QDir root(cleaned(folder));
        if (folder.isEmpty() || folders.contains(root.path(), Qt::CaseInsensitive)) {
            continue;
        }
        folders.append(root.path());

        QHash<QString, qint64> own; // joins `listed` after the folder: it holds no copy of itself
        QDirIterator           it(root.path(), QStringList{QStringLiteral("*.hdr"), QStringLiteral("*.exr")}, QDir::Files,
                                  QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QString relative = root.relativeFilePath(path);
            if (HiddenNames::inHiddenPath(path, root.path())) {
                continue; // a dot name, or inside a folder with one: hidden (hiddennames.h)
            }
            const qint64  size = it.fileInfo().size();
            const QString place = relative.toLower();
            if (const auto earlier = listed.constFind(place); earlier != listed.constEnd() && earlier.value() == size) {
                continue; // an earlier folder has this very file
            }
            own.insert(place, size);

            Scanned s;
            s.entry.path = path;
            // The category: the folder path relative to the hdri root — "" for uncategorized root
            // files, which therefore sort ahead of every named category.
            s.entry.category = relative.section(QLatin1Char('/'), 0, -2);
            s.entry.name = QFileInfo(path).completeBaseName();
            s.fileName = relative.section(QLatin1Char('/'), -1);
            scanned.push_back(std::move(s));
        }
        for (auto added = own.constBegin(); added != own.constEnd(); ++added) {
            listed.insert(added.key(), added.value());
        }
    }

    // Display order: category (subfolder) first, name within — case-insensitive. Stable: two
    // files of one place (the same name, another size) keep their folders' order.
    std::stable_sort(scanned.begin(), scanned.end(), [](const Scanned& a, const Scanned& b) {
        const int byCategory = a.entry.category.compare(b.entry.category, Qt::CaseInsensitive);
        if (byCategory != 0) {
            return byCategory < 0;
        }
        return a.fileName.compare(b.fileName, Qt::CaseInsensitive) < 0;
    });

    QList<HdriEntry> entries;
    entries.reserve(static_cast<qsizetype>(scanned.size()));
    for (Scanned& s : scanned) {
        entries.append(std::move(s.entry));
    }
    return entries;
}

QList<LibraryPaths::HdriEntry> LibraryPaths::hdriEntries() {
    return hdriEntriesIn({BuiltInLibrary::hdriDirectory(), hdriDirectory()});
}

QString LibraryPaths::hdriNamed(const QString& fileName) {
    if (fileName.isEmpty()) {
        return {};
    }
    const QList<HdriEntry> entries = hdriEntries();
    for (const HdriEntry& entry : entries) {
        if (QFileInfo(entry.path).fileName().compare(fileName, Qt::CaseInsensitive) == 0) {
            return entry.path;
        }
    }
    return {};
}

QString LibraryPaths::defaultHdri() {
    // An explicit <appDir>/environment.hdr (or .exr) override wins — checked here, in the one
    // resolution both the viewport and the Environment panel call, so the panel's caption can
    // never disagree with what the viewport loaded.
    for (const char* name : {"environment.hdr", "environment.exr"}) {
        const QString override =
            QCoreApplication::applicationDirPath() + QLatin1Char('/') + QLatin1String(name);
        if (QFileInfo::exists(override)) {
            return override;
        }
    }
    const QList<HdriEntry> entries = hdriEntries();
    for (const HdriEntry& entry : entries) {
        if (entry.name.compare(QLatin1String(kStockHdri), Qt::CaseInsensitive) == 0) {
            return entry.path;
        }
    }
    return entries.isEmpty() ? QString() : entries.first().path;
}
