// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_assetstore.cpp
 * @brief The asset store on folders of its own (CTest `asset-store-check`).
 *
 * The standard for where a saved asset's files live (src/assets/assetstore.h) — the asset, its
 * icon beside it, and its textures in a `.textures` folder beside both, named by relative paths
 * — is what makes a material's folder all the material needs. Checked here, in a folder made
 * in the OS temp directory and removed at the end:
 *
 * - COLLECTING: a texture beside the asset or in its folder's store is named where it is; any
 *   other is copied into `.textures/<asset>/`; the same bytes are stored once (and found under
 *   ANOTHER asset's subfolder); a copy never overwrites a different file; an image without a
 *   file is written there.
 * - FINDING: relative to the asset, then to the library's root, the absolute path, and at last
 *   by file name — beside the asset, in its store, anywhere in the library (the nearest).
 * - THE FILE OPERATIONS: rename, duplicate, move and delete take the icon and the textures
 *   along, keep every field of the file they do not know, and never remove a texture another
 *   asset of the folder still names.
 * - A TEXTURE NAMED LIKE ITS MATERIAL: `Wood.jpg` sampled by `Wood.psm` is a texture, not an
 *   icon — a rename, a move and a delete leave it where it is; an asset shown ONLY with such a
 *   picture is not renamed, copied or moved to where no browser would list it.
 * - AN UNREADABLE NEIGHBOUR: beside an asset that cannot be read (it may name anything) a move and
 *   a delete remove no texture.
 * - ALL OR NOTHING: a rename or a move that cannot finish (a file is open elsewhere) leaves the
 *   asset, its icon and its textures as they were, and takes away what it had written.
 * - PACKAGES: an asset or a folder zipped with what it needs, installed elsewhere and whole
 *   there; a file that is in the way is kept or replaced as asked; an archive whose entry
 *   would leave the destination — `../`, a backslash, an absolute path, a drive letter, an empty
 *   folder name — is refused for that entry, before anything is written.
 * - NAMES BEYOND ASCII: a material, its texture and its package under accented names.
 *
 * Exit code = number of failed checks (0 = green).
 */

#include "assetfileops.h"
#include "assetpackage.h"
#include "assetstore.h"

#include "checktool_qt.h"

#include <miniz.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QTemporaryDir>

#include <cstdio>

namespace {

using checktool::check;

/// A file of the test's own. One that cannot be written is a FAILED CHECK that names it
/// (checktool_qt.h): every check that then reads it would fail too, and none would say why.
bool write(const QString& path, const QByteArray& bytes) {
    return checktool::writeFile(path, bytes);
}

QByteArray read(const QString& path) {
    return checktool::readFile(path);
}

bool exists(const QString& path) {
    return QFileInfo::exists(path);
}

/// A saved material's text: the form the application writes, with one field it does not know.
QByteArray material(const QString& name, const QStringList& slotsAndSources) {
    QString textures;
    for (int i = 0; i + 1 < slotsAndSources.size(); i += 2) {
        QString source = slotsAndSources[i + 1];
        source.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        textures += QStringLiteral("%1      { \"slot\": \"%2\", \"source\": \"%3\" }").arg(i == 0 ? QString() : QStringLiteral(",\n"), slotsAndSources[i], source);
    }
    const QString text = QStringLiteral("{\n  \"format\": \"posestudio.material\",\n  \"futureField\": 7,\n  \"material\": {\n"
                                        "    \"roughness\": 0.25,\n    \"textures\": [\n%1\n    ]\n  },\n  \"name\": \"%2\",\n  \"version\": 1\n}\n")
                             .arg(textures, name);
    return text.toUtf8();
}

void checkCollecting(const QString& root) {
    const QString folder = root + QStringLiteral("/lib/Fabric");
    const QString outside = root + QStringLiteral("/elsewhere");
    write(folder + QStringLiteral("/beside.png"), "beside");
    write(folder + QStringLiteral("/.textures/Canvas/weave.png"), "weave-bytes");
    write(folder + QStringLiteral("/maps/deep.png"), "deep");
    write(outside + QStringLiteral("/color.png"), "color-one");
    write(outside + QStringLiteral("/other/color.png"), "color-two");
    write(outside + QStringLiteral("/renamed_weave.png"), "weave-bytes");

    AssetStore::TextureCollector collector(folder, QStringLiteral("Denim"));
    AssetStore::Placed           how = AssetStore::Placed::Failed;

    check(collector.addFile(folder + QStringLiteral("/beside.png"), &how) == QLatin1String("beside.png") && how == AssetStore::Placed::Linked,
          "a texture beside the asset is named where it is");
    check(collector.addFile(folder + QStringLiteral("/.textures/Canvas/weave.png"), &how) == QLatin1String(".textures/Canvas/weave.png") &&
              how == AssetStore::Placed::Linked,
          "a texture in the folder's store is named where it is");

    const QString color = collector.addFile(outside + QStringLiteral("/color.png"), &how);
    check(color == QLatin1String(".textures/Denim/color.png") && how == AssetStore::Placed::Copied &&
              read(folder + QStringLiteral("/.textures/Denim/color.png")) == "color-one" && exists(outside + QStringLiteral("/color.png")),
          "a texture from elsewhere is copied into .textures/<asset>/ (the original stays)");
    check(collector.addFile(outside + QStringLiteral("/color.png"), &how) == color && how == AssetStore::Placed::Copied &&
              QDir(folder + QStringLiteral("/.textures/Denim")).entryList(QDir::Files).size() == 1,
          "the same file handed over twice is one copy");
    check(collector.addFile(outside + QStringLiteral("/other/color.png"), &how) == QLatin1String(".textures/Denim/color_2.png") &&
              how == AssetStore::Placed::Copied && read(folder + QStringLiteral("/.textures/Denim/color.png")) == "color-one" &&
              read(folder + QStringLiteral("/.textures/Denim/color_2.png")) == "color-two",
          "a different file of the same name takes the next free name: nothing is overwritten");
    check(collector.addFile(outside + QStringLiteral("/renamed_weave.png"), &how) == QLatin1String(".textures/Canvas/weave.png") &&
              how == AssetStore::Placed::Reused && !exists(folder + QStringLiteral("/.textures/Denim/renamed_weave.png")),
          "the same bytes under another asset's subfolder are named there, not copied again");
    check(collector.addFile(folder + QStringLiteral("/maps/deep.png"), &how) == QLatin1String(".textures/Denim/deep.png") &&
              how == AssetStore::Placed::Copied,
          "a texture deeper in the asset's folder (not its store) is collected into the store");
    check(collector.addFile(outside + QStringLiteral("/gone.png"), &how).isEmpty() && how == AssetStore::Placed::Failed,
          "a file that is not there is not named");

    const QString written = collector.addBytes("gray-image", QStringLiteral("Denim_roughness.png"), &how);
    check(written == QLatin1String(".textures/Denim/Denim_roughness.png") && how == AssetStore::Placed::Copied &&
              read(folder + QStringLiteral("/.textures/Denim/Denim_roughness.png")) == "gray-image",
          "an image without a file is written into .textures/<asset>/");
    check(collector.addBytes("gray-image", QStringLiteral("Denim_roughness.png"), &how) == written && how == AssetStore::Placed::Reused,
          "… and the same image again is the file already there");
    check(collector.addBytes("gray-other", QStringLiteral("Denim_roughness.png"), &how) == QLatin1String(".textures/Denim/Denim_roughness_2.png") &&
              how == AssetStore::Placed::Copied,
          "… another image under the same name takes the next free name");

    // A second save (a new collector) finds what the first one stored.
    AssetStore::TextureCollector again(folder, QStringLiteral("Denim Blue"));
    check(again.addFile(outside + QStringLiteral("/color.png"), &how) == QLatin1String(".textures/Denim/color.png") &&
              how == AssetStore::Placed::Reused && !exists(folder + QStringLiteral("/.textures/Denim Blue")),
          "a variant saved into the folder shares the first one's file (no folder of its own is made for nothing)");

    // A read-only source: the copy is the user's to remove.
    write(outside + QStringLiteral("/locked.png"), "locked");
    QFile::setPermissions(outside + QStringLiteral("/locked.png"), QFileDevice::ReadOwner | QFileDevice::ReadUser);
    const QString locked = again.addFile(outside + QStringLiteral("/locked.png"), &how);
    check(how == AssetStore::Placed::Copied && QFile::remove(folder + QLatin1Char('/') + locked), "the copy of a read-only file can be removed again");
    QFile::setPermissions(outside + QStringLiteral("/locked.png"), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadUser | QFileDevice::WriteUser);

    check(AssetStore::texturesFolderName() == QLatin1String(".textures") && AssetStore::isTextureStore(QStringLiteral(".textures")) &&
              AssetStore::isTextureStore(QStringLiteral(".Textures")) && !AssetStore::isTextureStore(QStringLiteral("textures")) &&
              !AssetStore::isTextureStore(QStringLiteral(".texture")) && !AssetStore::isTextureStore(QStringLiteral("Denim")),
          "a folder named `.textures` (any case) is a texture store; one named `textures` is an ordinary folder");
}

void checkFinding(const QString& root) {
    const QString library = root + QStringLiteral("/find");
    const QString folder = library + QStringLiteral("/Materials/Wood");
    write(folder + QStringLiteral("/.textures/Oak/grain.png"), "grain");
    write(folder + QStringLiteral("/.textures/Oak/knots.png"), "knots");
    write(library + QStringLiteral("/Shared/bark.png"), "bark");
    write(library + QStringLiteral("/Far/Away/pores.png"), "far");
    write(library + QStringLiteral("/Materials/Near/pores.png"), "near");
    write(root + QStringLiteral("/abs/real.png"), "real");
    bool viaName = true;

    check(AssetStore::resolveTexture(QStringLiteral(".textures/Oak/grain.png"), folder, library, &viaName) == QDir::cleanPath(folder + QStringLiteral("/.textures/Oak/grain.png")) &&
              !viaName,
          "a relative path is found beside the asset");
    check(AssetStore::resolveTexture(QStringLiteral(".textures\\Oak\\grain.png"), folder, library, &viaName).endsWith(QLatin1String("/.textures/Oak/grain.png")) && !viaName,
          "… written with backslashes too");
    check(AssetStore::resolveTexture(QStringLiteral("Shared/bark.png"), folder, library, &viaName) == QDir::cleanPath(library + QStringLiteral("/Shared/bark.png")) && !viaName,
          "a relative path not beside the asset is tried from the library's root");
    check(AssetStore::resolveTexture(root + QStringLiteral("/abs/real.png"), folder, library, &viaName) == QDir::cleanPath(root + QStringLiteral("/abs/real.png")) && !viaName,
          "an absolute path that is there is itself");
    check(AssetStore::resolveTexture(QStringLiteral("C:/Users/SomeoneElse/Desktop/knots.png"), folder, library, &viaName).endsWith(QLatin1String("/.textures/Oak/knots.png")) && viaName,
          "an absolute path from another machine is found by its name in the asset's store");
    check(AssetStore::resolveTexture(QStringLiteral(".textures/Renamed/GRAIN.PNG"), folder, library, &viaName).endsWith(QLatin1String("/.textures/Oak/grain.png")) && viaName,
          "a relative path whose folder was renamed is found by its name (any case)");
    check(AssetStore::resolveTexture(QStringLiteral("old/pores.png"), folder, library, &viaName) == QDir::cleanPath(library + QStringLiteral("/Materials/Near/pores.png")) && viaName,
          "a file of that name elsewhere in the library is found: the nearest to the asset");
    check(AssetStore::resolveTexture(QStringLiteral("old/nowhere.png"), folder, library, &viaName).isEmpty() && !viaName, "a file that is nowhere is not found");
    check(AssetStore::resolveTexture(QStringLiteral("old/pores.png"), folder, QString(), &viaName).isEmpty(), "outside every library only the asset's own folder is searched");
    check(AssetStore::resolveTexture(QString(), folder, library).isEmpty(), "an empty source is nothing");

    // One resolver for all of an asset's sources (what a load keeps): the folders are listed
    // once, and each source is found as resolveTexture finds it alone.
    AssetStore::TextureResolver resolver(folder, library);
    const QString               pores = resolver.resolve(QStringLiteral("old/pores.png"), &viaName);
    bool                        same = pores == QDir::cleanPath(library + QStringLiteral("/Materials/Near/pores.png")) && viaName;
    same = same && resolver.resolve(QStringLiteral("C:/Users/SomeoneElse/Desktop/knots.png"), &viaName).endsWith(QLatin1String("/.textures/Oak/knots.png")) && viaName;
    same = same && resolver.resolve(QStringLiteral(".textures/Renamed/GRAIN.PNG"), &viaName).endsWith(QLatin1String("/.textures/Oak/grain.png")) && viaName;
    same = same && resolver.resolve(QStringLiteral("old/nowhere.png"), &viaName).isEmpty() && !viaName;
    same = same && resolver.resolve(QStringLiteral("elsewhere/bark.png"), &viaName) == QDir::cleanPath(library + QStringLiteral("/Shared/bark.png")) && viaName;
    same = same && resolver.resolve(QStringLiteral(".textures/Oak/grain.png"), &viaName) == QDir::cleanPath(folder + QStringLiteral("/.textures/Oak/grain.png")) && !viaName;
    check(same, "one resolver for several sources of an asset finds each as it is found alone");
}

void checkOperations(const QString& root) {
    const QString folder = root + QStringLiteral("/ops/Fabric");
    const QString other = root + QStringLiteral("/ops/Other");
    QDir().mkpath(other);
    write(folder + QStringLiteral("/.textures/Denim/color.png"), "denim-color");
    write(folder + QStringLiteral("/.textures/Denim/normal.png"), "shared-normal");
    write(folder + QStringLiteral("/.textures/Canvas/color.png"), "canvas-color");
    write(folder + QStringLiteral("/beside.png"), "beside");
    write(root + QStringLiteral("/ops/abs.png"), "absolute");
    const QString absolute = QDir::cleanPath(root + QStringLiteral("/ops/abs.png"));
    write(folder + QStringLiteral("/Denim.psm"),
          material(QStringLiteral("Denim"), {QStringLiteral("basecolor"), QStringLiteral(".textures/Denim/color.png"), QStringLiteral("normal"),
                                             QStringLiteral(".textures/Denim/normal.png"), QStringLiteral("roughness"), QStringLiteral("beside.png"),
                                             QStringLiteral("emission"), absolute, QStringLiteral("bump"), QStringLiteral(".textures/Denim/gone.png")}));
    write(folder + QStringLiteral("/Denim.png"), "denim-icon");
    write(folder + QStringLiteral("/Canvas.psm"),
          material(QStringLiteral("Canvas"), {QStringLiteral("basecolor"), QStringLiteral(".textures/Canvas/color.png"), QStringLiteral("normal"),
                                              QStringLiteral(".textures/Denim/normal.png")}));
    write(folder + QStringLiteral("/Canvas.png"), "canvas-icon");

    check(AssetStore::materialSources(folder + QStringLiteral("/Denim.psm")).size() == 5 &&
              AssetStore::materialSources(folder + QStringLiteral("/Denim.png")).isEmpty(),
          "a material's sources are read as written; another file has none");
    const QStringList own = AssetStore::materialOwnFiles(folder + QStringLiteral("/Denim.psm"));
    check(own.size() == 3 && own[0].endsWith(QLatin1String("/.textures/Denim/color.png")) && own[2].endsWith(QLatin1String("/beside.png")),
          "its own files: what it names in its folder that is there (not the absolute one, not the missing one)");
    check(AssetStore::iconsOf(folder + QStringLiteral("/Denim.psm")) == QStringList{QDir::cleanPath(folder + QStringLiteral("/Denim.png"))},
          "its icon is the picture beside it under its name");
    check(AssetStore::isOwnAsset(QStringLiteral("a/b/Gold.PSM")) && !AssetStore::isOwnAsset(QStringLiteral("a/b/figure.duf")),
          "a saved material is PoseStudio's own asset; another application's file is not");

    // --- names ---
    QString why;
    check(AssetStore::validAssetName(QStringLiteral("Gold (Matte) 1.5")) && !AssetStore::validAssetName(QStringLiteral(" "), &why) && !why.isEmpty() &&
              !AssetStore::validAssetName(QStringLiteral("a/b")) && !AssetStore::validAssetName(QStringLiteral("what?")) &&
              !AssetStore::validAssetName(QStringLiteral("dot.")),
          "a name: not empty, no path characters, no trailing dot");

    // --- rename ---
    AssetStore::Result r = AssetStore::renameAsset(folder + QStringLiteral("/Denim.psm"), QStringLiteral("Canvas"));
    check(!r.ok && !r.error.isEmpty() && exists(folder + QStringLiteral("/Denim.psm")) && read(folder + QStringLiteral("/Canvas.png")) == "canvas-icon",
          "a rename onto a name that is taken is refused, and nothing changes");
    r = AssetStore::renameAsset(folder + QStringLiteral("/Denim.psm"), QStringLiteral("bad:name"));
    check(!r.ok && exists(folder + QStringLiteral("/Denim.psm")), "a rename to a name a file cannot have is refused");
    r = AssetStore::renameAsset(folder + QStringLiteral("/Denim.psm"), QStringLiteral("Indigo"));
    const QByteArray renamed = read(folder + QStringLiteral("/Indigo.psm"));
    check(r.ok && r.path.endsWith(QLatin1String("/Indigo.psm")) && !exists(folder + QStringLiteral("/Denim.psm")) && !exists(folder + QStringLiteral("/Denim.png")) &&
              read(folder + QStringLiteral("/Indigo.png")) == "denim-icon",
          "a rename moves the file and its icon to the new name");
    check(renamed.contains("\"name\": \"Indigo\"") && renamed.contains("\"futureField\": 7") && renamed.contains("\"roughness\": 0.25") &&
              renamed.contains(".textures/Denim/color.png"),
          "… the name inside follows; every other field, known or not, is kept");
    check(AssetStore::materialOwnFiles(folder + QStringLiteral("/Indigo.psm")).size() == 3 && exists(folder + QStringLiteral("/.textures/Denim/color.png")),
          "… and its textures stay where they are, still its own");
    r = AssetStore::renameAsset(folder + QStringLiteral("/Indigo.psm"), QStringLiteral("INDIGO"));
    check(r.ok && QDir(folder).entryList({QStringLiteral("*.psm")}, QDir::Files).contains(QStringLiteral("INDIGO.psm")) &&
              QDir(folder).entryList({QStringLiteral("*.png")}, QDir::Files).contains(QStringLiteral("INDIGO.png")),
          "a change of case alone is a rename too");
    r = AssetStore::renameAsset(folder + QStringLiteral("/INDIGO.psm"), QStringLiteral("Denim"));
    check(r.ok && exists(folder + QStringLiteral("/Denim.psm")), "(renamed back)");

    // --- duplicate ---
    r = AssetStore::duplicateAsset(folder + QStringLiteral("/Denim.psm"));
    check(r.ok && r.path.endsWith(QLatin1String("/Denim copy.psm")) && read(folder + QStringLiteral("/Denim copy.png")) == "denim-icon" &&
              read(r.path).contains("\"name\": \"Denim copy\"") && AssetStore::materialOwnFiles(r.path).size() == 3,
          "a duplicate: \"<name> copy\" with a copy of the icon, naming the same textures");
    check(QDir(folder + QStringLiteral("/.textures/Denim")).entryList(QDir::Files).size() == 2 && !exists(folder + QStringLiteral("/.textures/Denim copy")),
          "… nothing in the store is copied for it");
    r = AssetStore::duplicateAsset(folder + QStringLiteral("/Denim.psm"));
    check(r.ok && r.path.endsWith(QLatin1String("/Denim copy 2.psm")), "a second duplicate is \"<name> copy 2\"");
    AssetStore::deleteAsset(folder + QStringLiteral("/Denim copy 2.psm"), /*permanently=*/true);

    // --- delete: a texture goes only when nobody is left to name it ---
    r = AssetStore::deleteAsset(folder + QStringLiteral("/Denim copy.psm"), /*permanently=*/true);
    check(r.ok && r.files == 0 && !exists(folder + QStringLiteral("/Denim copy.psm")) && !exists(folder + QStringLiteral("/Denim copy.png")) &&
              exists(folder + QStringLiteral("/.textures/Denim/color.png")) && exists(folder + QStringLiteral("/.textures/Denim/normal.png")),
          "deleting a duplicate removes the file and its icon; the textures the original names stay");

    // --- move ---
    write(other + QStringLiteral("/.textures/Linen/n.png"), "shared-normal"); // the destination has the normal map already
    write(other + QStringLiteral("/Canvas.psm"), "in the way");
    r = AssetStore::moveAsset(folder + QStringLiteral("/Canvas.psm"), other);
    check(!r.ok && exists(folder + QStringLiteral("/Canvas.psm")) && read(other + QStringLiteral("/Canvas.psm")) == "in the way",
          "a move onto a file of that name is refused, and nothing moves");
    QFile::remove(other + QStringLiteral("/Canvas.psm"));
    r = AssetStore::moveAsset(folder + QStringLiteral("/Denim.psm"), folder + QStringLiteral("/.textures"));
    check(!r.ok && exists(folder + QStringLiteral("/Denim.psm")), "an asset cannot be moved into a texture store");
    r = AssetStore::moveAsset(folder + QStringLiteral("/Denim.psm"), other + QStringLiteral("/.textures/Linen"));
    check(!r.ok && exists(folder + QStringLiteral("/Denim.psm")), "… nor into a folder inside ANOTHER folder's store");
    r = AssetStore::renameAsset(folder + QStringLiteral("/Denim.psm"), QStringLiteral(".Denim"));
    check(!r.ok && !r.error.isEmpty() && exists(folder + QStringLiteral("/Denim.psm")) && !AssetStore::validAssetName(QStringLiteral(".x")) &&
              AssetStore::validAssetName(QStringLiteral("x.y")),
          "an asset is not renamed to a name that begins with a dot (it would be hidden from the browser it was renamed in)");

    r = AssetStore::moveAsset(folder + QStringLiteral("/Denim.psm"), other);
    const QByteArray moved = read(other + QStringLiteral("/Denim.psm"));
    check(r.ok && r.path.endsWith(QLatin1String("/Other/Denim.psm")) && !exists(folder + QStringLiteral("/Denim.psm")) &&
              !exists(folder + QStringLiteral("/Denim.png")) && read(other + QStringLiteral("/Denim.png")) == "denim-icon",
          "a move takes the file and its icon to the new folder");
    check(read(other + QStringLiteral("/.textures/Denim/color.png")) == "denim-color" && moved.contains("\"source\": \".textures/Denim/color.png\""),
          "… its textures are collected into the new folder's store");
    check(moved.contains("\"source\": \".textures/Linen/n.png\"") && !exists(other + QStringLiteral("/.textures/Denim/normal.png")) && r.reused == 1 && r.files == 3,
          "… a texture the new folder's store already holds is named there, not copied");
    check(read(other + QStringLiteral("/.textures/Denim/beside.png")) == "beside" && exists(folder + QStringLiteral("/beside.png")) &&
              moved.contains("\"source\": \".textures/Denim/beside.png\""),
          "… a texture that lay beside it is copied into the store (the file beside the old place is not touched)");
    check(moved.contains(absolute.toUtf8()) && moved.contains(".textures/Denim/gone.png") && moved.contains("\"futureField\": 7"),
          "… an absolute path, a missing file's name and unknown fields are kept as they were");
    check(!exists(folder + QStringLiteral("/.textures/Denim/color.png")) && exists(folder + QStringLiteral("/.textures/Denim/normal.png")) &&
              exists(folder + QStringLiteral("/.textures/Canvas/color.png")),
          "… the old store loses what nobody there names, and keeps what another asset still names");
    check(AssetStore::materialOwnFiles(other + QStringLiteral("/Denim.psm")).size() == 3, "… and where it is now, all three are its own again");

    // --- delete: the last user of a texture takes it along, and the emptied folders ---
    r = AssetStore::deleteAsset(folder + QStringLiteral("/Canvas.psm"), /*permanently=*/true);
    check(r.ok && r.files == 2 && !exists(folder + QStringLiteral("/Canvas.psm")) && !exists(folder + QStringLiteral("/Canvas.png")) &&
              !exists(folder + QStringLiteral("/.textures")) && exists(folder + QStringLiteral("/beside.png")),
          "deleting the last asset that names them removes its textures and the emptied store; a file beside it stays");
    r = AssetStore::deleteAsset(folder + QStringLiteral("/Canvas.psm"), /*permanently=*/true);
    check(!r.ok && !r.error.isEmpty(), "deleting what is no longer there says so");

    // --- a texture NO material names is never removed: not by a move, not by a delete ---
    // (A map taken out of a slot and left in the store, a file the user put there: theirs to
    // keep or to clear out. Only what the moved or deleted material itself names goes with it.)
    const QString keep = root + QStringLiteral("/ops/Keep");
    const QString away = root + QStringLiteral("/ops/Away");
    QDir().mkpath(away);
    write(keep + QStringLiteral("/.textures/Tile/color.png"), "tile-color");
    write(keep + QStringLiteral("/.textures/Tile/unlinked.png"), "nobody names this");
    write(keep + QStringLiteral("/.textures/Slab/color.png"), "slab-color");
    write(keep + QStringLiteral("/.textures/Slab/older.png"), "a map taken out of a slot");
    write(keep + QStringLiteral("/.textures/loose.png"), "nor this");
    write(keep + QStringLiteral("/Tile.psm"), material(QStringLiteral("Tile"), {QStringLiteral("basecolor"), QStringLiteral(".textures/Tile/color.png")}));
    write(keep + QStringLiteral("/Slab.psm"), material(QStringLiteral("Slab"), {QStringLiteral("basecolor"), QStringLiteral(".textures/Slab/color.png")}));
    r = AssetStore::moveAsset(keep + QStringLiteral("/Tile.psm"), away);
    check(r.ok && !exists(keep + QStringLiteral("/.textures/Tile/color.png")) && read(away + QStringLiteral("/.textures/Tile/color.png")) == "tile-color" &&
              read(keep + QStringLiteral("/.textures/Tile/unlinked.png")) == "nobody names this" && exists(keep + QStringLiteral("/.textures/loose.png")),
          "a move takes the textures the material names; a file in the store that NO material names stays where it is");
    r = AssetStore::deleteAsset(keep + QStringLiteral("/Slab.psm"), /*permanently=*/true);
    check(r.ok && r.files == 1 && !exists(keep + QStringLiteral("/.textures/Slab/color.png")) &&
              read(keep + QStringLiteral("/.textures/Slab/older.png")) == "a map taken out of a slot" &&
              exists(keep + QStringLiteral("/.textures/Tile/unlinked.png")) && exists(keep + QStringLiteral("/.textures/loose.png")),
          "a delete takes the textures the material names and nobody else does; an unlinked file in the store is never touched");
}

/// A TEXTURE CALLED LIKE ITS MATERIAL IS STILL A TEXTURE: `Wood.jpg`, sampled by `Wood.psm`, is
/// not an icon — it stays where it is, and the source that names it stays true.
void checkSampledPicture(const QString& root) {
    const QString folder = root + QStringLiteral("/sampled/Wood");
    const QString away = root + QStringLiteral("/sampled/Away");
    QDir().mkpath(away);
    write(folder + QStringLiteral("/Wood.jpg"), "wood-texture");
    write(folder + QStringLiteral("/Wood.png"), "wood-icon");
    write(folder + QStringLiteral("/Wood.psm"), material(QStringLiteral("Wood"), {QStringLiteral("baseColor"), QStringLiteral("Wood.jpg")}));
    // (a neighbour that samples the same picture)
    write(folder + QStringLiteral("/Plank.png"), "plank-icon");
    write(folder + QStringLiteral("/Plank.psm"), material(QStringLiteral("Plank"), {QStringLiteral("baseColor"), QStringLiteral("Wood.jpg")}));

    check(AssetStore::iconsOf(folder + QStringLiteral("/Wood.psm")) == QStringList{QDir::cleanPath(folder + QStringLiteral("/Wood.png"))},
          "a picture the material samples is not its icon, though it carries its name");

    AssetStore::Result r = AssetStore::renameAsset(folder + QStringLiteral("/Wood.psm"), QStringLiteral("Oak"));
    bool               viaName = true;
    check(r.ok && read(folder + QStringLiteral("/Oak.png")) == "wood-icon" && read(folder + QStringLiteral("/Wood.jpg")) == "wood-texture" &&
              !exists(folder + QStringLiteral("/Oak.jpg")) &&
              AssetStore::resolveTexture(QStringLiteral("Wood.jpg"), folder, QString(), &viaName).endsWith(QLatin1String("/Wood/Wood.jpg")) && !viaName,
          "a rename takes the icon and leaves the sampled picture: the source still names a file that is there");

    r = AssetStore::duplicateAsset(folder + QStringLiteral("/Oak.psm"));
    check(r.ok && read(folder + QStringLiteral("/Oak copy.png")) == "wood-icon" && !exists(folder + QStringLiteral("/Oak copy.jpg")) &&
              !exists(folder + QStringLiteral("/Wood copy.jpg")),
          "a duplicate copies the icon, not the texture");

    r = AssetStore::moveAsset(folder + QStringLiteral("/Oak.psm"), away);
    check(r.ok && read(away + QStringLiteral("/Oak.png")) == "wood-icon" && read(away + QStringLiteral("/.textures/Oak/Wood.jpg")) == "wood-texture" &&
              !exists(away + QStringLiteral("/Wood.jpg")) && read(folder + QStringLiteral("/Wood.jpg")) == "wood-texture" &&
              AssetStore::materialOwnFiles(folder + QStringLiteral("/Plank.psm")).size() == 1,
          "a move collects the sampled picture into the new folder's store and leaves the old folder its file (a neighbour samples it)");

    r = AssetStore::deleteAsset(folder + QStringLiteral("/Oak copy.psm"), /*permanently=*/true);
    check(r.ok && !exists(folder + QStringLiteral("/Oak copy.png")) && read(folder + QStringLiteral("/Wood.jpg")) == "wood-texture",
          "a delete removes the asset and its icon; a file beside the asset that it samples is never touched");

    // NO ICON OF ITS OWN: shown only with the texture it samples. Renamed, copied or moved it
    // would be in no browser, so the three refuse and change nothing.
    write(folder + QStringLiteral("/Bark.jpg"), "bark-texture");
    write(folder + QStringLiteral("/Bark.psm"), material(QStringLiteral("Bark"), {QStringLiteral("baseColor"), QStringLiteral("Bark.jpg")}));
    const QByteArray bark = read(folder + QStringLiteral("/Bark.psm"));
    r = AssetStore::renameAsset(folder + QStringLiteral("/Bark.psm"), QStringLiteral("Cork"));
    const bool renameRefused = !r.ok && !r.error.isEmpty();
    r = AssetStore::duplicateAsset(folder + QStringLiteral("/Bark.psm"));
    const bool copyRefused = !r.ok && !r.error.isEmpty();
    r = AssetStore::moveAsset(folder + QStringLiteral("/Bark.psm"), away);
    const bool moveRefused = !r.ok && !r.error.isEmpty();
    check(renameRefused && copyRefused && moveRefused && read(folder + QStringLiteral("/Bark.psm")) == bark &&
              read(folder + QStringLiteral("/Bark.jpg")) == "bark-texture" && !exists(folder + QStringLiteral("/Cork.psm")) &&
              !exists(folder + QStringLiteral("/Bark copy.psm")) && !exists(away + QStringLiteral("/Bark.psm")) &&
              !exists(away + QStringLiteral("/.textures/Bark")),
          "an asset shown only with a texture it samples is not renamed, copied or moved out of the browser's sight");
    // … but where the new name or the new folder HAS a picture for it, it is listed there and goes.
    write(folder + QStringLiteral("/Cork.png"), "cork-picture");
    r = AssetStore::renameAsset(folder + QStringLiteral("/Bark.psm"), QStringLiteral("Cork"));
    check(r.ok && exists(folder + QStringLiteral("/Cork.psm")) && read(folder + QStringLiteral("/Bark.jpg")) == "bark-texture",
          "… unless a picture of the new name is there: then it stays listed, and is renamed");
    // A file no browser lists (no picture at all) has nothing to lose: the operations run.
    write(folder + QStringLiteral("/Bare.psm"), material(QStringLiteral("Bare"), {}));
    r = AssetStore::renameAsset(folder + QStringLiteral("/Bare.psm"), QStringLiteral("Plain"));
    check(r.ok && exists(folder + QStringLiteral("/Plain.psm")), "a material with no picture at all is renamed as before");
}

/// AN ASSET THAT CANNOT BE READ MAY NAME ANYTHING: beside one, no texture is removed.
void checkUnreadableSibling(const QString& root) {
    const QString folder = root + QStringLiteral("/unread/Fabric");
    const QString away = root + QStringLiteral("/unread/Away");
    QDir().mkpath(away);
    write(folder + QStringLiteral("/.textures/Denim/color.png"), "denim-color");
    write(folder + QStringLiteral("/.textures/Denim/normal.png"), "shared-normal");
    write(folder + QStringLiteral("/.textures/Linen/color.png"), "linen-color");
    write(folder + QStringLiteral("/Denim.psm"),
          material(QStringLiteral("Denim"), {QStringLiteral("basecolor"), QStringLiteral(".textures/Denim/color.png"), QStringLiteral("normal"),
                                             QStringLiteral(".textures/Denim/normal.png")}));
    write(folder + QStringLiteral("/Denim.png"), "denim-icon");
    write(folder + QStringLiteral("/Linen.psm"), material(QStringLiteral("Linen"), {QStringLiteral("basecolor"), QStringLiteral(".textures/Linen/color.png")}));
    write(folder + QStringLiteral("/Linen.png"), "linen-icon");
    // (It named Denim's normal map — but half of it is all that is on the disk just now.)
    write(folder + QStringLiteral("/Denim Blue.psm"), "{ \"format\": \"posestudio.material\", \"material\": { \"textures\": [ { \"slot\": \"normal\", \"sour");
    write(folder + QStringLiteral("/Denim Blue.png"), "blue-icon");
    write(folder + QStringLiteral("/Plain.psm"), material(QStringLiteral("Plain"), {}));

    bool readable = true;
    bool known = AssetStore::materialSources(folder + QStringLiteral("/Denim Blue.psm"), &readable).isEmpty() && !readable;
    known = known && AssetStore::materialOwnFiles(folder + QStringLiteral("/Plain.psm"), &readable).isEmpty() && readable;
    known = known && AssetStore::materialOwnFiles(folder + QStringLiteral("/Denim.psm"), &readable).size() == 2 && readable;
    check(known, "a material that cannot be read is told apart from one that names nothing");

    AssetStore::Result r = AssetStore::moveAsset(folder + QStringLiteral("/Linen.psm"), away);
    check(r.ok && exists(away + QStringLiteral("/Linen.psm")) && read(away + QStringLiteral("/.textures/Linen/color.png")) == "linen-color" &&
              !exists(folder + QStringLiteral("/Linen.psm")) && read(folder + QStringLiteral("/.textures/Linen/color.png")) == "linen-color" &&
              r.kept == QStringList{QStringLiteral(".textures/Linen/color.png")},
          "a move beside an asset that cannot be read takes its textures along and removes none from the old store");
    r = AssetStore::deleteAsset(folder + QStringLiteral("/Denim.psm"), /*permanently=*/true);
    check(r.ok && r.files == 0 && r.kept.size() == 2 && !exists(folder + QStringLiteral("/Denim.psm")) && !exists(folder + QStringLiteral("/Denim.png")) &&
              read(folder + QStringLiteral("/.textures/Denim/normal.png")) == "shared-normal" && exists(folder + QStringLiteral("/.textures/Denim/color.png")),
          "a delete beside it removes the asset and its icon and NO texture: the unreadable one may be what still names them");
}

/// AN OPERATION THAT CANNOT FINISH CHANGES NOTHING. A step is made to fail the way it fails in
/// practice: the file is open elsewhere (a sync client, a thumbnail being decoded), and on
/// Windows a file that is open cannot be renamed or removed. (On other systems it can, so there
/// is nothing here to hold a step back with: these checks are Windows's.)
void checkAllOrNothing(const QString& root) {
#ifdef Q_OS_WIN
    const QString folder = root + QStringLiteral("/atomic/Fabric");
    const QString other = root + QStringLiteral("/atomic/Other");
    QDir().mkpath(other);
    write(folder + QStringLiteral("/.textures/Wool/color.png"), "wool-color");
    write(folder + QStringLiteral("/Wool.psm"), material(QStringLiteral("Wool"), {QStringLiteral("basecolor"), QStringLiteral(".textures/Wool/color.png")}));
    write(folder + QStringLiteral("/Wool.png"), "wool-icon");
    AssetStore::Result r;

    {
        QFile held(folder + QStringLiteral("/Wool.png"));
        const bool holding = held.open(QIODevice::ReadOnly);
        r = AssetStore::renameAsset(folder + QStringLiteral("/Wool.psm"), QStringLiteral("Felt"));
        check(holding && !r.ok && !r.error.isEmpty() && r.path.isEmpty() && exists(folder + QStringLiteral("/Wool.psm")) && exists(folder + QStringLiteral("/Wool.png")) &&
                  !exists(folder + QStringLiteral("/Felt.psm")) && !exists(folder + QStringLiteral("/Felt.png")) &&
                  read(folder + QStringLiteral("/Wool.psm")).contains("\"name\": \"Wool\""),
              "a rename whose icon cannot be renamed renames nothing: the asset keeps its name and its picture");
    }
    {
        QFile held(folder + QStringLiteral("/Wool.psm"));
        const bool holding = held.open(QIODevice::ReadOnly);
        r = AssetStore::renameAsset(folder + QStringLiteral("/Wool.psm"), QStringLiteral("Felt"));
        check(holding && !r.ok && exists(folder + QStringLiteral("/Wool.psm")) && read(folder + QStringLiteral("/Wool.png")) == "wool-icon" &&
                  !exists(folder + QStringLiteral("/Felt.png")) && !exists(folder + QStringLiteral("/Felt.psm")),
              "… nor does one whose file cannot be renamed: the icon is given its name back");
    }
    {
        QFile held(folder + QStringLiteral("/Wool.psm"));
        const bool holding = held.open(QIODevice::ReadOnly);
        r = AssetStore::moveAsset(folder + QStringLiteral("/Wool.psm"), other);
        check(holding && !r.ok && !r.error.isEmpty() && exists(folder + QStringLiteral("/Wool.psm")) && exists(folder + QStringLiteral("/Wool.png")) &&
                  exists(folder + QStringLiteral("/.textures/Wool/color.png")) && !exists(other + QStringLiteral("/Wool.psm")) &&
                  !exists(other + QStringLiteral("/Wool.png")) && !exists(other + QStringLiteral("/.textures")),
              "a move that cannot remove the old file moves nothing: what it wrote in the new folder is taken away again");

        // (The new folder's store has the texture already: named there, so not the move's to remove.)
        write(other + QStringLiteral("/.textures/Kept/c.png"), "wool-color");
        r = AssetStore::moveAsset(folder + QStringLiteral("/Wool.psm"), other);
        check(!r.ok && read(other + QStringLiteral("/.textures/Kept/c.png")) == "wool-color" && !exists(other + QStringLiteral("/Wool.psm")) &&
                  !exists(other + QStringLiteral("/.textures/Wool")),
              "… and a texture the new folder's store already held stays there");
    }
    r = AssetStore::moveAsset(folder + QStringLiteral("/Wool.psm"), other);
    check(r.ok && !exists(folder + QStringLiteral("/Wool.psm")) && !exists(folder + QStringLiteral("/Wool.png")) &&
              read(other + QStringLiteral("/Wool.png")) == "wool-icon" && read(other + QStringLiteral("/Wool.psm")).contains(".textures/Kept/c.png"),
          "with the file free again the same move goes through");
#else
    Q_UNUSED(root);
#endif
}

/// A zip of two entries: `ok.txt`, and one NAMED @p name — whatever that is. The writer will
/// not write most hostile names (a leading slash, a drive letter, a backslash), so the entry is
/// written under a placeholder of the same length and the name's bytes are then replaced in the
/// archive: in the entry's local header and in the central directory (no checksum covers a
/// name). Empty, where the archive could not be made: the caller checks.
QByteArray zipWithEntryNamed(const QByteArray& name) {
    const QByteArray placeholder(name.size(), '~');
    mz_zip_archive   zip;
    mz_zip_zero_struct(&zip);
    bool made = mz_zip_writer_init_heap(&zip, 0, 0);
    made = made && mz_zip_writer_add_mem(&zip, "ok.txt", "fine", 4, MZ_DEFAULT_LEVEL);
    made = made && mz_zip_writer_add_mem(&zip, placeholder.constData(), "evil", 4, MZ_DEFAULT_LEVEL);
    void*  data = nullptr;
    size_t size = 0;
    made = made && mz_zip_writer_finalize_heap_archive(&zip, &data, &size);
    QByteArray bytes = made ? QByteArray(static_cast<const char*>(data), static_cast<qsizetype>(size)) : QByteArray();
    mz_free(data);
    mz_zip_writer_end(&zip);
    if (bytes.count(placeholder) != 2) { // (the local header's, the central directory's)
        return {};
    }
    bytes.replace(placeholder, name);
    return bytes;
}

void checkPackages(const QString& root) {
    const QString folder = root + QStringLiteral("/pack/Fabric");
    write(folder + QStringLiteral("/.textures/Denim/color.png"), "denim-color");
    write(folder + QStringLiteral("/.textures/Canvas/color.png"), "canvas-color");
    write(folder + QStringLiteral("/Denim.psm"), material(QStringLiteral("Denim"), {QStringLiteral("basecolor"), QStringLiteral(".textures/Denim/color.png")}));
    write(folder + QStringLiteral("/Denim.png"), "denim-icon");
    write(folder + QStringLiteral("/Canvas.psm"), material(QStringLiteral("Canvas"), {QStringLiteral("basecolor"), QStringLiteral(".textures/Canvas/color.png")}));
    write(folder + QStringLiteral("/Canvas.png"), "canvas-icon");
    write(folder + QStringLiteral("/Thumbs.db"), "clutter");

    // One asset: the file, its icon, its textures — and nothing of its neighbour.
    const QString     one = root + QStringLiteral("/pack/denim.zip");
    AssetStore::Result r = AssetStore::exportPackage({folder + QStringLiteral("/Denim.psm")}, one);
    check(r.ok && r.files == 3 && exists(one), "one asset is packed as three files: itself, its icon, its texture");
    const QString first = root + QStringLiteral("/pack/installed-one");
    QDir().mkpath(first);
    check(AssetStore::packageConflicts(one, first) == 0, "an empty folder has nothing in a package's way");
    r = AssetStore::installPackage(one, first, /*replaceExisting=*/false);
    check(r.ok && r.files == 3 && r.kept.isEmpty() && read(first + QStringLiteral("/Denim.psm")) == read(folder + QStringLiteral("/Denim.psm")) &&
              read(first + QStringLiteral("/Denim.png")) == "denim-icon" && read(first + QStringLiteral("/.textures/Denim/color.png")) == "denim-color" &&
              !exists(first + QStringLiteral("/Canvas.psm")),
          "installed elsewhere it is whole: the same files in the same layout");
    check(AssetStore::resolveTexture(QStringLiteral(".textures/Denim/color.png"), first, QString()) == QDir::cleanPath(first + QStringLiteral("/.textures/Denim/color.png")),
          "… and the installed material finds its texture");
    r = AssetStore::installPackage(one, first, /*replaceExisting=*/false);
    check(r.ok && r.files == 0 && r.kept.isEmpty(), "installing it again writes nothing: every file is there, the same");

    // A file in the way: kept, or replaced, as asked.
    write(first + QStringLiteral("/Denim.png"), "my own icon");
    check(AssetStore::packageConflicts(one, first) == 1, "a file with other content is one conflict");
    r = AssetStore::installPackage(one, first, /*replaceExisting=*/false);
    check(r.ok && r.files == 0 && r.kept == QStringList{QStringLiteral("Denim.png")} && read(first + QStringLiteral("/Denim.png")) == "my own icon",
          "… left as it is when not told to replace, and listed");
    r = AssetStore::installPackage(one, first, /*replaceExisting=*/true);
    check(r.ok && r.files == 1 && r.kept.isEmpty() && read(first + QStringLiteral("/Denim.png")) == "denim-icon", "… replaced when told to");

    // A whole folder: under its own name, everything in it but the clutter.
    const QString all = root + QStringLiteral("/pack/fabric.zip");
    r = AssetStore::exportPackage({folder}, all);
    check(r.ok && r.files == 6, "a folder is packed with everything in it (not Thumbs.db)");
    // (What the browser asks before it packs a large folder: counted from the same listing.)
    const AssetStore::PackageSize whole = AssetStore::packageSize({folder});
    qint64                        bytes = 0;
    for (const char* file : {"/Denim.psm", "/Denim.png", "/Canvas.psm", "/Canvas.png", "/.textures/Denim/color.png", "/.textures/Canvas/color.png"}) {
        bytes += QFileInfo(folder + QLatin1String(file)).size();
    }
    check(whole.files == 6 && whole.bytes == bytes && AssetStore::packageSize({folder + QStringLiteral("/Denim.psm")}).files == 3 &&
              AssetStore::packageSize({root + QStringLiteral("/pack/nothing-here.psm")}).files == 0,
          "a package is counted before it is packed: the same files, and their size on disk");
    const QString second = root + QStringLiteral("/pack/installed-all");
    QDir().mkpath(second);
    r = AssetStore::installPackage(all, second, false);
    check(r.ok && r.files == 6 && read(second + QStringLiteral("/Fabric/Canvas.psm")) == read(folder + QStringLiteral("/Canvas.psm")) &&
              read(second + QStringLiteral("/Fabric/.textures/Canvas/color.png")) == "canvas-color" && !exists(second + QStringLiteral("/Fabric/Thumbs.db")),
          "… and unpacks as that folder");
    // Two assets of one folder: relative to the folder they share.
    const QString two = root + QStringLiteral("/pack/two.zip");
    r = AssetStore::exportPackage({folder + QStringLiteral("/Denim.psm"), folder + QStringLiteral("/Canvas.psm")}, two);
    check(r.ok && r.files == 6, "two assets of one folder are packed together");

    // What is not a package, and what is a hostile one.
    write(root + QStringLiteral("/pack/not.zip"), "this is not an archive");
    r = AssetStore::installPackage(root + QStringLiteral("/pack/not.zip"), second, false);
    check(!r.ok && !r.error.isEmpty() && AssetStore::packageConflicts(root + QStringLiteral("/pack/not.zip"), second) == -1, "a file that is no archive is refused");
    // THE HOSTILE ONES: an entry whose name would leave the destination. Each is refused FOR
    // THAT ENTRY (the message names it: an archive that failed to install for any other reason
    // — it was empty, or damaged — must not pass as "refused") and before anything is written.
    const QString third = root + QStringLiteral("/pack/victim/inner");
    QDir().mkpath(third);
    // (First that the archives made here are sound: the same two entries under a harmless name
    // install. Without this every refusal below could be the patched archive's own fault.)
    const QString harmless = root + QStringLiteral("/pack/harmless.zip");
    const QByteArray harmlessBytes = zipWithEntryNamed("sub/fine.txt");
    write(harmless, harmlessBytes);
    r = AssetStore::installPackage(harmless, third, true);
    check(!harmlessBytes.isEmpty() && r.ok && r.files == 2 && read(third + QStringLiteral("/sub/fine.txt")) == "evil" && read(third + QStringLiteral("/ok.txt")) == "fine",
          "(an archive made by the test with a harmless entry name installs: both files)");
    QFile::remove(third + QStringLiteral("/ok.txt"));
    QDir(third + QStringLiteral("/sub")).removeRecursively();
    struct Hostile {
        const char* entry;  ///< the entry's name in the archive
        const char* named;  ///< what of it the refusal must say
        const char* what;
    };
    for (const Hostile& h : {Hostile{"../evil.txt", "evil.txt", "an entry that climbs out of the destination (`../`)"},
                             Hostile{"..\\evil.txt", "evil.txt", "... written with a backslash (`..\\`)"},
                             Hostile{"/abs.txt", "abs.txt", "an entry with an absolute path"},
                             Hostile{"C:/abs.txt", "abs.txt", "an entry with a drive letter"},
                             Hostile{"a//b.txt", "b.txt", "an entry with an empty folder name in its path"}}) {
        const QString    hostile = root + QStringLiteral("/pack/hostile.zip");
        const QByteArray archive = zipWithEntryNamed(h.entry);
        write(hostile, archive);
        r = AssetStore::installPackage(hostile, third, true);
        const bool nothingWritten = !exists(third + QStringLiteral("/ok.txt")) && QDir(third).isEmpty() &&
                                    !exists(root + QStringLiteral("/pack/victim/evil.txt")) && !exists(third + QStringLiteral("/abs.txt")) &&
                                    !exists(third + QStringLiteral("/a/b.txt"));
        check(!archive.isEmpty() && !r.ok && r.error.contains(QLatin1String(h.named)) && nothingWritten && AssetStore::packageConflicts(hostile, third) == -1,
              (std::string("a package is refused, for that entry and before anything is written: ") + h.what).c_str());
    }
    r = AssetStore::exportPackage({root + QStringLiteral("/pack/nothing-here.psm")}, root + QStringLiteral("/pack/empty.zip"));
    check(!r.ok && !exists(root + QStringLiteral("/pack/empty.zip")), "nothing to pack writes no package");
}

/// NAMES THAT ARE NOT ASCII: a material, its folder of textures and a texture named with
/// accented letters go through a rename and through a package (whose entry names are UTF-8) and
/// are the same names afterwards. (The literals are spelled as code points: the file compiles
/// the same whatever a compiler takes its source to be written in.)
void checkForeignNames(const QString& root) {
    const QString cafe = QStringLiteral("Caf\u00e9 Cr\u00e8me");                      // "Café Crème"
    const QString texture = QStringLiteral(".textures/Caf\u00e9/co\u00fcleur.png");  // ".textures/Café/coüleur.png"
    const QString zoe = QStringLiteral("Zo\u00eb");                                   // "Zoë"
    const QString folder = root + QStringLiteral("/names/Mat\u00e9riaux");            // "Matériaux"
    write(folder + QLatin1Char('/') + texture, "couleur");
    write(folder + QLatin1Char('/') + cafe + QStringLiteral(".psm"), material(cafe, {QStringLiteral("basecolor"), texture}));
    write(folder + QLatin1Char('/') + cafe + QStringLiteral(".png"), "icon");

    check(AssetStore::materialSources(folder + QLatin1Char('/') + cafe + QStringLiteral(".psm")) == QStringList{texture} &&
              AssetStore::materialOwnFiles(folder + QLatin1Char('/') + cafe + QStringLiteral(".psm")).size() == 1,
          "names beyond ASCII: a material names its texture, and the texture is found as its own");
    AssetStore::Result r = AssetStore::renameAsset(folder + QLatin1Char('/') + cafe + QStringLiteral(".psm"), zoe);
    const QString      renamed = folder + QLatin1Char('/') + zoe + QStringLiteral(".psm");
    check(r.ok && exists(renamed) && read(folder + QLatin1Char('/') + zoe + QStringLiteral(".png")) == "icon" &&
              read(renamed).contains(QStringLiteral("\"name\": \"%1\"").arg(zoe).toUtf8()) && AssetStore::materialOwnFiles(renamed).size() == 1,
          "... renamed to another such name: the file, its icon, the name inside (as UTF-8), its texture still its own");

    const QString zip = root + QStringLiteral("/names/zo\u00eb.zip");
    r = AssetStore::exportPackage({renamed}, zip);
    const QString there = root + QStringLiteral("/names/install\u00e9");
    QDir().mkpath(there);
    const AssetStore::Result installed = AssetStore::installPackage(zip, there, false);
    check(r.ok && r.files == 3 && installed.ok && installed.files == 3 && read(there + QLatin1Char('/') + zoe + QStringLiteral(".psm")) == read(renamed) &&
              read(there + QLatin1Char('/') + texture) == "couleur" && AssetStore::materialOwnFiles(there + QLatin1Char('/') + zoe + QStringLiteral(".psm")).size() == 1,
          "... and packed and installed elsewhere, every file is there under the same name");
}

/// What the tool says of itself: for --help, and for an argument it does not know.
const char* const kUsage =
    "usage: PoseStudioAssetStoreCheck    the checks of the asset store: where a saved asset's files live (CTest asset-store-check); it takes no arguments\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {}, kUsage); code >= 0) {
        return code;
    }
    QCoreApplication app(argc, argv);
    QTemporaryDir    temp;
    if (!temp.isValid()) {
        std::printf("FAIL no temporary folder\n");
        return 1;
    }
    const QString root = QDir::cleanPath(temp.path());

    checkCollecting(root);
    checkFinding(root);
    checkOperations(root);
    checkSampledPicture(root);
    checkUnreadableSibling(root);
    checkAllOrNothing(root);
    checkPackages(root);
    checkForeignNames(root);

    return checktool::finish();
}
