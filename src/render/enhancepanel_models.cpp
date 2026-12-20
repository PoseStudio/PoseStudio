// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancepanel_models.cpp
 * @brief The AI Enhance tab's MODEL group: the list of models the pass can run, the first-use
 *        download, and the links to the models folder and to Civitai. See enhancepanel.h.
 *
 * THE MODELS ARE THE SERVICE'S (enhance/enhanceservice.h, one a process): its store knows which
 * models this machine has and which can run; this file only shows them. The list is filled again
 * whenever the service says its choices changed (a file read by a helper in the background, a
 * model downloaded) and whenever the list is opened.
 */

#include "enhancepanel.h"

#include "civitailinks.h"
#include "enhancedownloaddialog.h"
#include "enhancepanel_detail.h"
#include "enhanceservice.h"
#include "menupickerbutton.h"

#include <QDir>
#include <QFileInfo>
#include <QPushButton>

namespace pose {

EnhanceService* EnhancePanel::enhanceService() {
    return helperPresent() ? EnhanceService::instance() : nullptr;
}

EnhanceService* EnhancePanel::existingEnhanceService() {
    return helperPresent() ? EnhanceService::existing() : nullptr;
}

const EnhanceModelChoice* EnhancePanel::modelChoice(const QString& key) const {
    EnhanceService* models = enhanceService();
    return models != nullptr ? models->choice(models->pickChoice(key)) : nullptr;
}

QString EnhancePanel::wantedDownload() const {
    // (The CHOSEN model as it stands — not what the pass said when it last could not run: that word
    // outlived another model being chosen, or the download itself, and Render AI then opened the
    // download dialog for a model nobody had asked for, at every press until the next render.)
    const EnhanceModelChoice* choice = chosenModel();
    return (choice != nullptr && choice->standard && !choice->ready) ? choice->manifestId : QString();
}

bool EnhancePanel::negativeTakesEffect() const {
    const EnhanceModelChoice* choice = chosenModel();
    return choice != nullptr && choice->recipe.negativeTakesEffect();
}

bool EnhancePanel::modelMakesCloseups() const {
    const EnhanceModelChoice* choice = chosenModel();
    return choice != nullptr && choice->recipe.hasCloseups();
}

bool EnhancePanel::modelMakesFaceCloseup() const {
    const EnhanceModelChoice* choice = chosenModel();
    return choice != nullptr && choice->recipe.hasFaceCloseup();
}

void EnhancePanel::fillModels() {
    EnhanceService* models = existingEnhanceService();
    if (models == nullptr) {
        return;
    }
    QList<MenuPickerButton::Item> items;
    m_modelKeys.clear();
    for (const EnhanceModelChoice& c : models->choices()) {
        QString label = c.name;
        if (!c.ready) {
            label = c.standard ? tr("%1 (not downloaded)").arg(c.name) : tr("%1 (cannot run)").arg(c.name);
        }
        items.append({label, false, c.note});
        m_modelKeys << c.key;
    }
    // What else the folder holds, greyed — so a file put in it is never simply missing from the
    // list: the files a helper is still reading, the files that are no model the pass runs, and
    // the files at the folder's top, in no model folder (where the user's own went before the
    // folder was laid out as ComfyUI's).
    const auto greyedLine = [&](const QString& label, const QString& tip) {
        items.append({label, false, tip, false});
        m_modelKeys << QString();
    };
    const int                         unread = static_cast<int>(models->store().unprobedFiles().size());
    const QVector<EnhanceRefusedFile> refused = models->store().refusedFiles();
    const QStringList                 stray = models->store().strayFiles();
    if ((unread > 0 || !refused.isEmpty() || !stray.isEmpty()) && !items.isEmpty()) {
        items.last().separatorAfter = true;
    }
    if (unread > 0) {
        greyedLine(enhancepanel::readingLine(unread),
                   tr("New files in the models folder are being looked at; the ones that are models appear here."));
    }
    if (!refused.isEmpty()) {
        greyedLine(refused.size() == 1 ? tr("1 other file is no model it can run")
                                       : tr("%1 other files are no model it can run").arg(refused.size()),
                   enhancepanel::listedRefused(refused));
    }
    if (!stray.isEmpty()) {
        QStringList names;
        for (const QString& path : stray) {
            names << QFileInfo(path).fileName();
        }
        greyedLine(stray.size() == 1 ? tr("1 file is in no model folder") : tr("%1 files are in no model folder").arg(stray.size()),
                   tr("At the top of the AI models folder, where no model is looked for. Move a model into its "
                      "checkpoints folder (or diffusion_models, for a diffusion model alone) and a LoRA into its loras "
                      "folder:")
                       + QLatin1Char('\n') + enhancepanel::listed(names));
    }
    if (items.isEmpty()) {
        greyedLine(tr("No model"), tr("There is no AI Enhance model description beside the helper."));
    }
    m_model->setItems(items);
    m_model->setCurrentIndex(qMax(0, static_cast<int>(m_modelKeys.indexOf(models->pickChoice(m_modelKey))))); // (silent)
    m_openModels->setToolTip(tr("Open the AI models folder, where the model list's models are: %1\n\nPut a model file of "
                                "your own (.gguf or .safetensors) in its checkpoints folder, or in its diffusion_models folder "
                                "if it is a diffusion model alone, and it is in the list the next time the list is opened.")
                                 .arg(QDir::toNativeSeparators(models->modelsFolder())));
    // (The model's own prompt may have changed with the list — a model downloaded, its settings
    // file read — and so may what the chosen model can do.)
    followDefaultPrompt();
    syncControls();
}

bool EnhancePanel::offerDownload() {
    const QString manifestId = wantedDownload();
    if (manifestId.isEmpty() || m_offeringDownload) {
        return false;
    }
    m_offeringDownload = true;
    const bool downloaded = EnhanceDownloadDialog::offer(this, manifestId);
    m_offeringDownload = false;
    fillModels();
    emit settingsChanged();
    return downloaded;
}

void EnhancePanel::openModelsFolder() {
    EnhanceService* models = enhanceService();
    enhancepanel::openFolder("the models folder:",
                             models != nullptr ? models->modelsFolder() : EnhanceModelStore::defaultModelsFolder());
}

QUrl EnhancePanel::lorasPageForModel(QStringList* baseModels) const {
    const EnhanceModelChoice* choice = chosenModel();
    if (choice == nullptr) {
        return QUrl();
    }
    // (What a model's maker calls it: the name it is shown under, and its file's or its
    // manifest's name — a standard model's key is "standard:<id>", a user's model's its path.)
    QStringList names{choice->name};
    names.append(choice->standard ? choice->manifestId : QFileInfo(choice->key).completeBaseName());
    const QStringList bases = civitai::loraBaseModelsFor(choice->family, names);
    if (baseModels != nullptr) {
        *baseModels = bases;
    }
    return civitai::lorasPage(bases);
}

void EnhancePanel::findModelsOnline() {
    enhancepanel::openPage("the models page:", civitai::modelsPage());
}

} // namespace pose
