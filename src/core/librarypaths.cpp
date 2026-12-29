// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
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
#include "importformats.h" // panoramaExtensions: which files are panoramas
#include "pathrules.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QSet>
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

// How paths are compared (core/pathrules.h): clean form, any case.
using PathRules::cleanedPath;
using PathRules::samePath;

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

namespace {

// The folder of @p root's own listing named @p wanted — spelled exactly so if there is one, else
// in whatever case it has; "" if the library has none. (Asked of the listing, so the path is
// spelled as the folder is on disk: on Windows "HDRI" would "exist" for a folder named "hdri"
// too, and name it in the wrong case; on a file system that tells the two apart, a library must
// keep reading the folder it has.)
QString folderNamed(const QDir& root, const QStringList& folders, const char* wantedName) {
    const QString wanted = QLatin1String(wantedName);
    if (folders.contains(wanted)) {
        return root.filePath(wanted);
    }
    for (const QString& name : folders) {
        if (name.compare(wanted, Qt::CaseInsensitive) == 0) {
            return root.filePath(name);
        }
    }
    return {};
}

} // namespace

QString LibraryPaths::hdriDirectory() {
    // "HDRIs" — or, in a library that has no folder of that name, the one it has under the
    // EARLIER name: "hdri" as it was created up to 0.4.4, "HDRI" after it. Nothing of a user's
    // is renamed, so a library from then keeps its folder and is read from it.
    const QDir        root(userLibraryRoot());
    const QStringList folders = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const char* name : {Constants::LIBRARY_HDRI_DIRNAME, Constants::LIBRARY_HDRI_LEGACY_DIRNAME}) {
        if (const QString folder = folderNamed(root, folders, name); !folder.isEmpty()) {
            return folder;
        }
    }
    return root.filePath(QLatin1String(Constants::LIBRARY_HDRI_DIRNAME));
}

QStringList LibraryPaths::hdriDirectories() {
    // hdriDirectory() first; then the folder of the earlier name, where the library has BOTH (a
    // user who made "HDRIs" by hand beside an "hdri" from an earlier version keeps seeing what
    // is in the older one).
    QStringList       all{hdriDirectory()};
    const QDir        root(userLibraryRoot());
    const QStringList folders = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (const QString legacy = folderNamed(root, folders, Constants::LIBRARY_HDRI_LEGACY_DIRNAME);
        !legacy.isEmpty() && !samePath(legacy, all.first())) {
        all.append(legacy);
    }
    return all;
}

namespace {

// Whether a folder of the user's library may be made now (see LibraryPaths::Create).
bool mayCreate(LibraryPaths::Create when) {
    return when == LibraryPaths::Create::Always || QDir(LibraryPaths::userLibraryRoot()).exists();
}

} // namespace

QString LibraryPaths::ensureHdriDirectory(Create when) {
    const QString dir = hdriDirectory();
    if (mayCreate(when)) {
        QDir().mkpath(dir);
    }
    return dir;
}

QString LibraryPaths::backdropDirectory() {
    const QDir        root(userLibraryRoot());
    const QStringList folders = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (const QString folder = folderNamed(root, folders, Constants::LIBRARY_BACKDROPS_DIRNAME); !folder.isEmpty()) {
        return folder;
    }
    return root.filePath(QLatin1String(Constants::LIBRARY_BACKDROPS_DIRNAME));
}

QString LibraryPaths::lutDirectory() {
    const QDir        root(userLibraryRoot());
    const QStringList folders = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (const QString folder = folderNamed(root, folders, Constants::LIBRARY_LUTS_DIRNAME); !folder.isEmpty()) {
        return folder;
    }
    return root.filePath(QLatin1String(Constants::LIBRARY_LUTS_DIRNAME));
}

QString LibraryPaths::ensureLutDirectory(Create when) {
    const QString dir = lutDirectory();
    if (mayCreate(when)) {
        QDir().mkpath(dir);
    }
    return dir;
}

QString LibraryPaths::materialsDirectory() {
    if (const QString lever = qEnvironmentVariable("POSESTUDIO_MATERIALS_DIR"); !lever.isEmpty()) {
        return cleanedPath(lever);
    }
    // "Materials" — or the folder of that name the library already HAS, in whatever case, as
    // with its panorama folder (hdriDirectory): on a file system that tells case apart, a
    // library with a folder "materials" must keep reading that one, and no "Materials" may be
    // made beside it.
    const QDir        root(userLibraryRoot());
    const QStringList folders = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (const QString folder = folderNamed(root, folders, Constants::LIBRARY_MATERIALS_DIRNAME); !folder.isEmpty()) {
        return folder;
    }
    return root.filePath(QLatin1String(Constants::LIBRARY_MATERIALS_DIRNAME));
}

QString LibraryPaths::ensureMaterialsDirectory(Create when) {
    const QString dir = materialsDirectory();
    // (The lever's folder is the developer's own choice for the run: always made.)
    if (qEnvironmentVariableIsSet("POSESTUDIO_MATERIALS_DIR") || mayCreate(when)) {
        QDir().mkpath(dir);
    }
    return dir;
}

QStringList LibraryPaths::materialsLibraryRoots() {
    // The user's folder is made if it is missing (an install that predates it gets it the first
    // time the tab is built) — but only INSIDE A LIBRARY THAT IS THERE. This runs at every start,
    // and for a user who renamed or removed "My PoseStudio Library" on purpose the root falls
    // back to the Documents default: made unconditionally, the folder they removed came back at
    // every launch (the database bootstrap takes care not to fight that removal; this did).
    const QString own = ensureMaterialsDirectory(Create::IfLibraryExists);
    if (qEnvironmentVariableIsSet("POSESTUDIO_MATERIALS_DIR")) {
        return {own}; // the lever: that folder, and nothing beside it
    }
    // The built-in library first, as in the Asset Manager's tree. A copy that came without stock
    // materials (its folder is not there) has the user's alone; a user without a library of
    // their own has the stock materials alone, until a material is saved (which makes the
    // folder: MaterialPanel's Save asks for it with Create::Always).
    QStringList   roots;
    const QString stock = BuiltInLibrary::materialsDirectory();
    if (QFileInfo(stock).isDir() && !samePath(stock, own)) {
        roots.append(stock);
    }
    if (QFileInfo(own).isDir()) {
        roots.append(own);
    }
    return roots;
}

QString LibraryPaths::materialsRootLabel(const QString& root) {
    if (samePath(root, BuiltInLibrary::materialsDirectory())) {
        return BuiltInLibrary::displayName(); // (also when it is read from the source tree's "assets")
    }
    const QFileInfo info(cleanedPath(root));
    const bool      ofUserLibrary = !qEnvironmentVariableIsSet("POSESTUDIO_MATERIALS_DIR") && samePath(root, materialsDirectory());
    const QString   name = ofUserLibrary ? QDir(info.absolutePath()).dirName() : info.fileName();
    return name.isEmpty() ? QDir::toNativeSeparators(info.absoluteFilePath()) : name;
}

QString LibraryPaths::libraryRootOf(const QString& folder) {
    QStringList roots = AssetLibraries::enabledPaths();
    roots.append(materialsDirectory());
    QString best;
    for (const QString& candidate : std::as_const(roots)) {
        const QString root = cleanedPath(candidate);
        // (The OUTERMOST: a search by file name should see the whole library.)
        if (PathRules::isOrUnder(folder, root) && (best.isEmpty() || root.size() < best.size())) {
            best = root;
        }
    }
    return best;
}

namespace {

// THE ONE SCAN of the two image lists (the HDRI menu's panoramas, the backdrop pictures):
// every file matching @p patterns under @p folders, as LibraryPaths::hdriEntriesIn says.
QList<LibraryPaths::HdriEntry> imageEntriesIn(const QStringList& imageFolders, const QStringList& patterns,
                                              bool skipOtherFilesPictures = false);

} // namespace

QList<LibraryPaths::HdriEntry> LibraryPaths::hdriEntriesIn(const QStringList& hdriFolders) {
    return imageEntriesIn(hdriFolders, pose::ImportFormats::namePatterns(pose::ImportFormats::panoramaExtensions()));
}

QList<LibraryPaths::HdriEntry> LibraryPaths::backdropEntries() {
    // (A picture that is another file's thumbnail — a link's "Wikimedia Commons.png" beside its
    // "Wikimedia Commons.html",
    // a material's icon — is no backdrop: skipOtherFilesPictures.)
    return imageEntriesIn(QStringList{BuiltInLibrary::backdropDirectory(), backdropDirectory()},
                          pose::ImportFormats::namePatterns(pose::ImportFormats::backdropImageExtensions()), true);
}

QString LibraryPaths::backdropNamed(const QString& fileName) {
    if (fileName.isEmpty()) {
        return {};
    }
    const QList<HdriEntry> entries = backdropEntries();
    for (const HdriEntry& entry : entries) {
        if (QFileInfo(entry.path).fileName().compare(fileName, Qt::CaseInsensitive) == 0) {
            return entry.path;
        }
    }
    return {};
}

QList<LibraryPaths::HdriEntry> LibraryPaths::lutEntries() {
    return imageEntriesIn(QStringList{BuiltInLibrary::lutDirectory(), lutDirectory()},
                          QStringList{QStringLiteral("*.cube")});
}

QString LibraryPaths::lutNamed(const QString& fileName) {
    if (fileName.isEmpty()) {
        return {};
    }
    const QList<HdriEntry> entries = lutEntries();
    for (const HdriEntry& entry : entries) {
        if (QFileInfo(entry.path).fileName().compare(fileName, Qt::CaseInsensitive) == 0) {
            return entry.path;
        }
    }
    return {};
}

namespace {

/// Whether @p file is ANOTHER FILE'S PICTURE — the Asset Manager's thumbnail rule (assetscan.h):
/// a file of another kind beside it under its name ("Wikimedia Commons.html" for "Wikimedia
/// Commons.png"), or the file
/// its name names ("Chrome.psm" for "Chrome.psm.png").
bool isAnotherFilesPicture(const QFileInfo& file, const QStringList& patterns) {
    const QDir    dir = file.dir();
    const QString base = file.completeBaseName();
    if (base.contains(QLatin1Char('.')) && QFileInfo::exists(dir.filePath(base))) {
        return true;
    }
    const QStringList peers = dir.entryList(QStringList{base + QStringLiteral(".*")}, QDir::Files);
    for (const QString& peer : peers) {
        if (peer.compare(file.fileName(), Qt::CaseInsensitive) != 0 && !QDir::match(patterns, peer)) {
            return true;
        }
    }
    return false;
}

QList<LibraryPaths::HdriEntry> imageEntriesIn(const QStringList& hdriFolders, const QStringList& patterns,
                                              bool skipOtherFilesPictures) {
    using LibraryPaths::HdriEntry;
    // The sort key is the file name WITH its extension (how the flat folder listed before
    // categorization existed), which the entry doesn't otherwise carry — so keep it beside the
    // entry for the sort instead of re-deriving it per comparison.
    struct Scanned {
        HdriEntry entry;
        QString   fileName;
    };
    std::vector<Scanned> scanned;

    // What the folders before the one being read hold: "place|size", the place being where the
    // file stands in the menu (category/file name, lower case). A later folder's file with the
    // same place and size is a copy.
    //
    // A file under a first-level folder is ALSO filed at its place without that folder: the
    // built-in library's first level says where its panoramas come from ("Poly Haven/Studios/
    // X.hdr"), and the copies an installer up to 0.4.4 put into the user's library lie without
    // it ("Studios/X.hdr") — the same panorama, to be listed once.
    QSet<QString> listed;
    QStringList   folders; // (the same folder named twice is read once)
    const auto    filed = [](const QString& place, qint64 size) {
        return place + QLatin1Char('|') + QString::number(size);
    };

    for (const QString& folder : hdriFolders) {
        const QDir root(cleanedPath(folder));
        if (folder.isEmpty() || folders.contains(root.path(), Qt::CaseInsensitive)) {
            continue;
        }
        folders.append(root.path());

        QSet<QString> own; // joins `listed` after the folder: it holds no copy of itself
        QDirIterator  it(root.path(), patterns, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QString relative = root.relativeFilePath(path);
            if (HiddenNames::inHiddenPath(path, root.path())) {
                continue; // a dot name, or inside a folder with one: hidden (hiddennames.h)
            }
            if (skipOtherFilesPictures && isAnotherFilesPicture(it.fileInfo(), patterns)) {
                continue;
            }
            const qint64  size = it.fileInfo().size();
            const QString place = relative.toLower();
            if (listed.contains(filed(place, size))) {
                continue; // an earlier folder has this very file
            }
            own.insert(filed(place, size));
            if (const qsizetype firstLevel = place.indexOf(QLatin1Char('/')); firstLevel > 0) {
                own.insert(filed(place.mid(firstLevel + 1), size));
            }

            Scanned s;
            s.entry.path = path;
            // The category: the folder path relative to the panorama folder — "" for uncategorized root
            // files, which therefore sort ahead of every named category.
            s.entry.category = relative.section(QLatin1Char('/'), 0, -2);
            s.entry.name = QFileInfo(path).completeBaseName();
            s.fileName = relative.section(QLatin1Char('/'), -1);
            scanned.push_back(std::move(s));
        }
        listed.unite(own);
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

} // namespace

QList<LibraryPaths::HdriEntry> LibraryPaths::hdriEntries() {
    return hdriEntriesIn(QStringList{BuiltInLibrary::hdriDirectory()} + hdriDirectories());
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
