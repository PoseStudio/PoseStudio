// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file materialpanel_files.cpp
 * @brief MaterialPanel's material FILES: Save (the `.psm` and its icon), Import, and a saved or
 *        MaterialX material applied to the selected materials — the dialogs and messages around the
 *        viewport's own save / apply. See materialpanel.h.
 */

#include "materialpanel.h"

#include "assetfileops.h"   // forbiddenNameCharacters (what a file name cannot hold)
#include "assetscan.h"      // pathsWithin (is the remembered save folder still in the library), samePath
#include "builtinlibrary.h" // the library that ships with the application is not saved into
#include "constants.h"
#include "filedialogs.h"    // the application's open dialog (Import)
#include "importformats.h"  // the material file's extension
#include "librarypaths.h"   // the Materials library folder
#include "preferencesmanager.h"
#include "viewportwidget.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QInputDialog>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>

namespace pose {

void MaterialPanel::saveMaterial() {
    if (!m_viewport || !m_view.valid || m_view.zone < 0) {
        return;
    }
    // Where: the Materials library — the folder of it saved into last, while that is still
    // inside the library (a category is saved into again and again), else its root.
    PreferencesManager& prefs = PreferencesManager::instance();
    const QString       key = QString::fromLatin1(Constants::PREF_LAST_MATERIAL_DIR);
    const QString       library = LibraryPaths::ensureMaterialsDirectory();
    QString             start = prefs.rememberedDirectory(key, library);
    if (AssetScan::pathsWithin({start}, {library}).isEmpty()) {
        start = library;
    }
    // The name offered: the material's, less what a file name cannot hold.
    QString suggested = m_view.zone < static_cast<int>(m_view.zones.size())
                            ? QString::fromStdString(m_view.zones[static_cast<std::size_t>(m_view.zone)])
                            : tr("Material");
    // (The store's own list — AssetStore::forbiddenNameCharacters, what its Rename refuses.)
    static const QString kForbidden = AssetStore::forbiddenNameCharacters();
    for (QChar& c : suggested) {
        if (kForbidden.contains(c)) {
            c = QLatin1Char('-');
        }
    }
    const QString extension = ImportFormats::materialFileExtension();
    QString       path = QFileDialog::getSaveFileName(this, tr("Save Material"), QDir(start).filePath(suggested + extension),
                                                      tr("PoseStudio Material (*%1)").arg(extension));
    if (path.isEmpty()) {
        return;
    }
    if (!path.endsWith(extension, Qt::CaseInsensitive)) {
        path += extension;
    }
    const QFileInfo file(path);
    // The icon lies beside the file under its name.
    const QString iconPath = file.absoluteDir().filePath(file.completeBaseName() + QStringLiteral(".png"));
    const QString refusal = saveRefusal(path, iconPath);
    if (!refusal.isEmpty()) {
        QMessageBox::information(this, tr("Save Material"), refusal);
        return; // nothing is saved, and the folder is not remembered
    }
    prefs.setValue(key, file.absolutePath());

    // (The file dialog has already asked about replacing the FILE.) An icon that is there is the
    // user's to keep or to have made again.
    bool makeIcon = true;
    if (QFileInfo::exists(iconPath)) {
        const IconChoice choice = askIconOverwrite(file.completeBaseName());
        if (choice == IconChoice::Cancel) {
            return; // nothing is saved
        }
        makeIcon = choice == IconChoice::Recreate;
    }

    // The textures go WITH the material — copied into a `.textures` folder beside it — unless
    // Preferences > Assets says to name them where they are (assets/assetstore.h).
    const bool         copyTextures = prefs.getValue(QString::fromLatin1(Constants::PREF_MATERIAL_COPY_TEXTURES), true).toBool();
    QString            error;
    MaterialSaveReport report;
    // THE WINDOW WAITS BEHIND A NOTE, not a frozen button, FROM THE SAVE ON: the save copies the
    // material's texture files into its folder and writes out the maps that have no file (a
    // library skin's 4K maps: seconds), and then a render engine traces the icon's ball (the
    // first time on a graphics card, several seconds more). The note was raised for the icon
    // alone until 2026-12-01, and the copying froze the window behind a pressed Save button.
    // Window-modal, so the same Save cannot be started again under the icon's render, which
    // waits in a nested event loop.
    QProgressDialog busy(tr("Saving the material..."), QString(), 0, 0, this);
    busy.setWindowTitle(tr("Save Material"));
    busy.setWindowModality(Qt::WindowModal);
    busy.setMinimumDuration(0);
    busy.setCancelButton(nullptr);
    busy.show();
    QGuiApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    if (!m_viewport->saveMaterialFile(path, copyTextures, &error, &report)) {
        busy.close();
        QMessageBox::warning(this, tr("Save Material"), error);
        return;
    }
    bool iconFailed = false;
    if (makeIcon) {
        busy.setLabelText(tr("Rendering the material's icon..."));
        QGuiApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        const QImage icon = m_viewport->renderMaterialIcon(Constants::MATERIAL_ICON_SIZE);
        iconFailed = icon.isNull() || !icon.save(iconPath, "PNG");
    }
    busy.close();
    emit materialSaved(path);

    QStringList notes;
    if (iconFailed) {
        notes << tr("The icon could not be written, so the material will not be listed in the Materials Library until it has one "
                    "(an image named like the file, beside it).");
    }
    if (report.notCopied > 0) {
        notes << tr("%n texture file(s) could not be copied into the material's \".textures\" folder. The material refers to "
                    "them where they are, and will not find them on another computer.", nullptr, report.notCopied);
    }
    if (report.leftOut > 0) {
        notes << (copyTextures
                      ? tr("%n map(s) of this material could not be written out as files: the saved material does not include them.",
                           nullptr, report.leftOut)
                      : tr("%n map(s) of this material exist only inside the model's file and have no file of their own to refer to: "
                           "the saved material does not include them. (With \"Copy texture files when saving a material\" on, in "
                           "Preferences > Assets, they are written out beside the material.)", nullptr, report.leftOut));
    }
    if (!notes.isEmpty()) {
        QMessageBox::information(this, tr("Save Material"),
                                 tr("The material was saved as \"%1\".").arg(file.fileName()) + QStringLiteral("\n\n") +
                                     notes.join(QStringLiteral("\n\n")));
    }
}

QString MaterialPanel::saveRefusal(const QString& path, const QString& iconPath) const {
    const QFileInfo file(path);
    // THE BUILT-IN LIBRARY IS NOT SAVED INTO. An installed copy's is replaced by every update and
    // the library browsers offer no way to rename or delete what is in it: a material saved
    // there (with its ".textures") would be a stray file nobody can remove from inside the
    // application. The browsers refuse a move and a package install into it with these words
    // (AssetManagerWidget::refuseBuiltInLibrary); Save was the one writer that did not ask. A
    // developer's copy, whose built-in library is the source tree's own folder, saves there —
    // that is how a stock material is made.
    if (BuiltInLibrary::readOnly(file.absolutePath())) {
        return tr("\"%1\" is the library that ships with PoseStudio. It is replaced when the application is updated, "
                  "so nothing can be put into it. Choose a folder of your own library instead.")
            .arg(BuiltInLibrary::displayName());
    }
    // THE ICON IS NEVER ONE OF THE MATERIAL'S OWN TEXTURES. A material's icon is the picture named
    // like it, beside it — and a texture of that name in that folder (a zone "Wood" wearing
    // "Wood.png", saved as "Wood" where the picture lies) is linked where it is, not copied:
    // Save's question would then call the texture "an icon", and Recreate Icon would write the
    // rendered ball over it — the saved material would wear its own icon as its texture.
    if (QFileInfo::exists(iconPath)) {
        for (const std::string& map : m_view.mapPaths) {
            if (map.empty()) {
                continue;
            }
            const QString texture = QFileInfo(QString::fromStdString(textureSourcePath(map))).absoluteFilePath();
            if (AssetScan::samePath(texture, iconPath)) {
                return tr("\"%1\" in that folder is one of this material's own texture files. A material's icon is the "
                          "picture named like it, beside it: saved as \"%2\", the material would take that texture for "
                          "its icon, and a new icon would replace the texture. Nothing was saved. Choose another name "
                          "for the material.")
                    .arg(QFileInfo(iconPath).fileName(), file.fileName());
            }
        }
    }
    return QString();
}

MaterialPanel::IconChoice MaterialPanel::askIconOverwrite(const QString& name) {
    QMessageBox box(QMessageBox::Question, tr("Save Material"), tr("\"%1\" already has an icon.").arg(name), QMessageBox::NoButton, this);
    box.setInformativeText(tr("Recreate the icon from the material as it is now, and overwrite the old one?"));
    QPushButton* recreate = box.addButton(tr("Recreate Icon"), QMessageBox::YesRole);
    QPushButton* keep = box.addButton(tr("Keep Existing Icon"), QMessageBox::NoRole);
    QPushButton* cancel = box.addButton(QMessageBox::Cancel);
    for (QPushButton* button : {recreate, keep, cancel}) {
        button->setProperty("testId", QStringLiteral("materials.iconquestion")); // (0 recreate, 1 keep, 2 cancel)
    }
    box.setDefaultButton(recreate);
    box.exec();
    if (box.clickedButton() == recreate) {
        return IconChoice::Recreate;
    }
    return box.clickedButton() == keep ? IconChoice::Keep : IconChoice::Cancel; // (closed by Esc or its corner: nothing is saved)
}

void MaterialPanel::previewIconQuestion(int) {
    askIconOverwrite(m_view.valid && m_view.zone >= 0 && m_view.zone < static_cast<int>(m_view.zones.size())
                         ? QString::fromStdString(m_view.zones[static_cast<std::size_t>(m_view.zone)])
                         : tr("Material"));
}

void MaterialPanel::importMaterial() {
    if (!m_viewport || !m_view.valid || m_view.zone < 0) {
        return;
    }
    // (The application's open dialog, core/filedialogs.h — it starts in the folder a material was
    // imported from last, and remembers the chosen file's: material packs are downloaded and
    // unpacked into one place, and imported from there one after another.)
    const QString path = FileDialogs::openFileName(
        this, tr("Import Material"), Constants::PREF_LAST_MATERIALX_DIR,
        tr("Material Files (*.mtlx *.psm *.duf);;MaterialX Files (*.mtlx);;PoseStudio Materials (*.psm);;Shader and Material Presets (*.duf)"));
    if (path.isEmpty()) {
        return; // cancelled
    }
    applyMaterialFile(path);
}

void MaterialPanel::applyMaterialFile(const QString& path) {
    if (!m_viewport) {
        return;
    }
    // A MATERIALX document may hold several materials: which one is the user's to say.
    QString material;
    QString error;
    if (pose::ImportFormats::isMaterialXFile(path)) {
        const QStringList names = m_viewport->materialNamesIn(path, &error);
        if (names.isEmpty()) {
            QMessageBox::information(this, tr("Apply Material"), error);
            return;
        }
        material = names.first();
        if (names.size() > 1) {
            bool chosen = false;
            material = QInputDialog::getItem(this, tr("Apply Material"),
                                             tr("\"%1\" holds %n material(s). Apply which one?", nullptr, static_cast<int>(names.size()))
                                                 .arg(QFileInfo(path).fileName()),
                                             names, 0, /*editable=*/false, &chosen);
            if (!chosen) {
                return;
            }
        }
    }
    int         missing = 0;
    QStringList notes;
    if (!m_viewport->applyMaterialFile(path, &error, &missing, nullptr, material, &notes)) {
        QMessageBox::information(this, tr("Apply Material"), error);
        return;
    }
    refresh();
    QStringList said;
    if (missing > 0) {
        // (`missing` counts a file that was not found AND one that was found and is no readable image.)
        said << tr("%n texture file(s) of \"%1\" could not be used: not found where the material says, nor by name "
                   "beside it or anywhere in its library — or found, and not readable as an image. Those slots were "
                   "left empty.", nullptr, missing)
                    .arg(QFileInfo(path).fileName());
    }
    if (!notes.isEmpty()) {
        // What a MaterialX document describes that a PoseStudio material cannot hold.
        said << tr("Not everything in this material could be carried over:") + QStringLiteral("\n\n") + notes.join(QStringLiteral("\n\n"));
    }
    if (!said.isEmpty()) {
        QMessageBox box(missing > 0 ? QMessageBox::Warning : QMessageBox::Information, tr("Apply Material"), said.join(QStringLiteral("\n\n")),
                        QMessageBox::Ok, this);
        box.exec();
    }
}

} // namespace pose
