// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file enhanceservice_app.cpp
 * @brief EnhanceService::applicationFolders(): the AI Enhance models folder of THIS installation
 *        — the one Preferences > Assets names, or the default. A file of its own so that the check
 *        tools compile the service without the preferences.
 */

#include "enhanceservice.h"

#include "constants.h"
#include "preferencesmanager.h"
#include "runmode.h"

#include <QDir>

namespace pose {

QString EnhanceService::configuredModelsFolder() {
    return PreferencesManager::instance().getValue(Constants::PREF_ENHANCE_MODELS_FOLDER).toString().trimmed();
}

EnhanceModelStore::Folders EnhanceService::applicationFolders() {
    if (RunMode::isolated()) {
        // A scripted or probing run reads the models folder a lever names (else the default) and
        // the folders POSESTUDIO_ENHANCE_USER_DIRS adds, never the stored preference, and makes
        // none: what a test reads must not depend on how the machine is set up.
        const QStringList lever =
            qEnvironmentVariable("POSESTUDIO_ENHANCE_USER_DIRS").split(QLatin1Char(';'), Qt::SkipEmptyParts);
        return EnhanceModelStore::defaultFolders(QString(), lever);
    }
    EnhanceModelStore::Folders folders = EnhanceModelStore::defaultFolders(configuredModelsFolder());
    // The models folder and its folders, laid out as ComfyUI's (enhancemodels.h's EnhanceFolder):
    // made the first time the pass is used, so that the Render window's "Open Models Folder" and
    // "Open LoRAs Folder" open folders that say where a file goes. (Folders already there — the
    // user's ComfyUI models folder, named in Preferences — are left as they are.)
    QDir().mkpath(folders.standard);
    const QDir root(folders.standard);
    for (const char* name : {EnhanceFolder::kCheckpoints, EnhanceFolder::kDiffusionModels, EnhanceFolder::kLoras,
                             EnhanceFolder::kTextEncoders, EnhanceFolder::kVae}) {
        QDir().mkpath(root.filePath(QLatin1String(name)));
    }
    return folders;
}

} // namespace pose
