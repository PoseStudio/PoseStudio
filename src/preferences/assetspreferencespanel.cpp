// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file assetspreferencespanel.cpp
 * @brief Implements the "Assets" preferences page.
 */

#include "assetspreferencespanel.h"

#include "assetlibraries.h"
#include "assetlibraryprompt.h"
#include "constants.h"
#include "enhanceservice.h"
#include "pathrules.h"
#include "preferencesmanager.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QUrl>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QListWidget>
#include <QSize>
#include <QAbstractItemView>
#include <QPushButton>

// QListWidgetItem data roles used in m_libraryList:
//   Qt::UserRole     — AssetLibraryID (int)
//   Qt::UserRole + 1 — raw AssetLibraryPath (QString)
//
// The built-in library (AssetLibraryIsBuiltIn = 1, "Built-In") is deliberately excluded from
// this list — it's always present and not user-manageable, so it has nothing to add/remove
// here. It still appears in the Asset Manager tree itself. Every table access goes through
// the AssetLibraries repository (core/assetlibraries.h), never hand-written SQL.

AssetsPreferencesPanel::AssetsPreferencesPanel(QWidget* parent)
    : PreferencesPanel(tr("Assets"), parent) {

    addDescription(
        tr("Asset folders are scanned for 3D models, poses, and other assets. Add the root "
           "folder of each library you want to browse in the Asset Manager. Double-click a "
           "folder to jump to it."));

    m_libraryList = new QListWidget(this);
    m_libraryList->setObjectName(QStringLiteral("AssetLibraryList"));
    m_libraryList->setSelectionMode(QAbstractItemView::SingleSelection);
    contentLayout()->addWidget(m_libraryList);

    auto* buttonRow = new QHBoxLayout();
    auto* addButton = new QPushButton(tr("Add Asset Folder..."), this);
    auto* removeButton = new QPushButton(tr("Remove Selected"), this);
    removeButton->setEnabled(false);
    buttonRow->addWidget(addButton);
    buttonRow->addWidget(removeButton);
    buttonRow->addStretch(1);
    contentLayout()->addLayout(buttonRow);

    connect(m_libraryList, &QListWidget::itemSelectionChanged, this, [this, removeButton]() {
        removeButton->setEnabled(!m_libraryList->selectedItems().isEmpty());
    });
    connect(m_libraryList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        emit navigateToLibraryRequested(item->data(Qt::UserRole + 1).toString());
    });
    connect(addButton, &QPushButton::clicked, this, &AssetsPreferencesPanel::promptAddLibrary);
    connect(removeButton, &QPushButton::clicked, this, &AssetsPreferencesPanel::removeSelectedLibrary);

    // WHERE A SAVED MATERIAL'S TEXTURES GO (assets/assetstore.h): copied beside it by default, so
    // that a material's folder is all the material needs; off, the files are named where they are.
    contentLayout()->addSpacing(12);
    auto* copyTextures = new QCheckBox(tr("Copy texture files when saving a material"), this);
    copyTextures->setProperty("testId", QStringLiteral("assets.copytextures"));
    copyTextures->setChecked(PreferencesManager::instance().getValue(Constants::PREF_MATERIAL_COPY_TEXTURES, true).toBool());
    contentLayout()->addWidget(copyTextures);
    addDescription(
        tr("When on, saving a material copies the texture files it uses into a \".textures\" folder beside it "
           "(a file that is already there is not copied twice), so the material keeps working when its folder is "
           "moved, shared or opened on another computer. When off, the material refers to the files where they "
           "are, and stops finding them if they move."));
    connect(copyTextures, &QCheckBox::toggled, this, [](bool enabled) {
        PreferencesManager::instance().setValue(Constants::PREF_MATERIAL_COPY_TEXTURES, enabled ? "1" : "0");
    });

    // THE AI ENHANCE MODELS FOLDER (render/enhance/enhancemodelstore.h): the one folder every AI
    // Enhance model is in — the standard one, downloaded into it, and model files of the user's own —
    // laid out as a ComfyUI models folder is (since 2026-12-13), so that it may be ComfyUI's own.
    contentLayout()->addSpacing(12);
    addDescription(
        tr("AI models folder: the Render window's AI Enhance pass finds its models here, laid out as ComfyUI's models "
           "folder is (you may name ComfyUI's own). The standard model is downloaded into its diffusion_models, "
           "text_encoders and vae folders; a model file of your own put in its checkpoints folder (or diffusion_models, "
           "for a diffusion model alone) is in the pass's Model list, and a LoRA put in its loras folder in its LoRA "
           "lists."));
    m_enhanceFolder = new QLineEdit(this);
    m_enhanceFolder->setObjectName(QStringLiteral("PreferencesPathField"));
    m_enhanceFolder->setReadOnly(true);
    m_enhanceFolder->setProperty("testId", QStringLiteral("assets.enhancefolder"));
    contentLayout()->addWidget(m_enhanceFolder);
    auto* enhanceRow = new QHBoxLayout();
    auto* changeModels = new QPushButton(tr("Change Folder..."), this);
    changeModels->setProperty("testId", QStringLiteral("assets.enhancefolder.change"));
    auto* openModels = new QPushButton(tr("Open Folder"), this);
    openModels->setProperty("testId", QStringLiteral("assets.enhancefolder.open"));
    m_enhanceDefault = new QPushButton(tr("Use Default"), this);
    m_enhanceDefault->setProperty("testId", QStringLiteral("assets.enhancefolder.default"));
    m_enhanceDefault->setToolTip(tr("The default AI models folder: %1")
                                     .arg(QDir::toNativeSeparators(pose::EnhanceModelStore::defaultModelsFolder())));
    enhanceRow->addWidget(changeModels);
    enhanceRow->addWidget(openModels);
    enhanceRow->addWidget(m_enhanceDefault);
    enhanceRow->addStretch(1);
    contentLayout()->addLayout(enhanceRow);
    showEnhanceFolder();
    connect(changeModels, &QPushButton::clicked, this, [this]() {
        const QString folder =
            QFileDialog::getExistingDirectory(this, tr("AI Models Folder"), QDir::fromNativeSeparators(m_enhanceFolder->text()));
        if (!folder.isEmpty()) {
            setEnhanceFolder(folder);
        }
    });
    connect(openModels, &QPushButton::clicked, this, [this]() {
        const QString folder = QDir::fromNativeSeparators(m_enhanceFolder->text());
        QDir().mkpath(folder);
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    });
    connect(m_enhanceDefault, &QPushButton::clicked, this, [this]() { setEnhanceFolder(QString()); });

    reloadLibraries();
}

void AssetsPreferencesPanel::showEnhanceFolder() {
    const QString configured = pose::EnhanceService::configuredModelsFolder();
    const QString shown = configured.isEmpty() ? pose::EnhanceModelStore::defaultModelsFolder() : configured;
    m_enhanceFolder->setText(QDir::toNativeSeparators(shown));
    m_enhanceDefault->setEnabled(!configured.isEmpty());
}

void AssetsPreferencesPanel::setEnhanceFolder(const QString& folder) {
    const QString before = QDir::fromNativeSeparators(m_enhanceFolder->text());
    const QString after = folder.isEmpty() ? pose::EnhanceModelStore::defaultModelsFolder() : folder;
    PreferencesManager::instance().setValue(Constants::PREF_ENHANCE_MODELS_FOLDER,
                                            folder.isEmpty() ? QString() : PathRules::cleanedPath(folder));
    showEnhanceFolder();
    if (PathRules::samePath(before, after)) {
        return;
    }
    // The models already in the old folder are not moved (gigabytes, and the user's): said, once.
    if (QDirIterator(before, {QStringLiteral("*.gguf"), QStringLiteral("*.safetensors")}, QDir::Files,
                     QDirIterator::Subdirectories)
            .hasNext()) {
        QMessageBox::information(
            this, tr("AI Models Folder"),
            tr("The model files in %1 stay where they are. Move them into the new folder to keep using them; "
               "PoseStudio's standard model is otherwise downloaded again the next time AI Enhance needs it.")
                .arg(QDir::toNativeSeparators(before)));
    }
    if (pose::EnhanceService* service = pose::EnhanceService::existing()) {
        service->refresh();
    }
}

void AssetsPreferencesPanel::reloadLibraries() {
    m_libraryList->clear();

    // userManaged() logs a query failure itself; the list simply stays empty.
    const QList<AssetLibraries::Library> libraries = AssetLibraries::userManaged();
    for (const AssetLibraries::Library& lib : libraries) {
        auto* item = new QListWidgetItem(lib.path, m_libraryList);
        item->setData(Qt::UserRole, lib.id);
        item->setData(Qt::UserRole + 1, lib.path);
        // Set row height here rather than via QSS ::item top/bottom padding — on the default
        // delegate, vertical QSS padding inflates the selection box past the layout rect (the
        // oversized highlight + hover clipping). A fixed sizeHint keeps the row tight. (The
        // Preferences nav list applies the same fix — PreferencesDialog::addPanel.)
        item->setSizeHint(QSize(0, 28));
    }
}

void AssetsPreferencesPanel::promptAddLibrary() {
    // (The dialog flow is shared with the Asset Manager's own link: assetlibraryprompt.h.)
    if (!AssetLibraryPrompt::addLibrary(this)) return;
    reloadLibraries();
    emit librariesChanged();
}

void AssetsPreferencesPanel::removeSelectedLibrary() {
    QListWidgetItem* selected = m_libraryList->currentItem();
    if (!selected) return;

    if (!AssetLibraries::remove(selected->data(Qt::UserRole).toInt())) {
        return; // logged by the repository
    }

    reloadLibraries();
    emit librariesChanged();
}
