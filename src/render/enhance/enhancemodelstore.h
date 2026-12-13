// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancemodelstore.h
 * @brief Which AI Enhance models this machine has, and which of them can run: the store's folders,
 *        the standard models' manifests, the user's own model files and what the helper read
 *        them as.
 *
 * THE FOLDERS (Folders, defaultFolders()):
 *  - THE DESCRIPTIONS — `<helper folder>/models`: the standard models' manifests and the
 *    families' settings (enhancemodels.h), shipped beside the helper.
 *  - THE MODELS FOLDER — ONE folder for every model (2026-12-12, at the user's word: "a folder
 *    where all models are stored including the default one"): where the downloader
 *    (enhancedownloader.h) puts a standard model's files, at its top, under the names its
 *    manifest gives, AND where the user puts model files of their own, at the top or in folders
 *    of their own four deep (`.gguf`, `.safetensors`; hidden names — a leading dot — passed
 *    over, as the library browsers pass them over). By default
 *    `QStandardPaths::AppLocalDataLocation/AI Models` (defaultModelsFolder()): not roaming, not
 *    Documents — models are gigabytes, and a Documents folder is often a synced one; Preferences
 *    > Assets names another (PREF_ENHANCE_MODELS_FOLDER), and POSESTUDIO_ENHANCE_MODELS_DIR
 *    another for a run. It is Folders::standard, and the first of Folders::user.
 *  - A file at the folder's top that bears the name of a standard model's file IS that file,
 *    and no model of the user's (it is never read as one). The same name in a folder of the
 *    user's is the user's.
 *  - Folders::user may name more folders walked the same way (the check tools', a scripted
 *    run's POSESTUDIO_ENHANCE_USER_DIRS); the application names none.
 *
 * A STANDARD MODEL is installed when every file of its manifest is in the standard folder AT
 * ITS SIZE. Its checksum is checked once, by the downloader, before the file takes its name; a
 * scan never reads gigabytes.
 *
 * A FILE OF THE USER'S is a model only once the helper has read it (EnhanceProber): its family,
 * and whether it carries its own text encoder and VAE. Those results are kept in a cache file,
 * by path, size and date, so a file is read once — again when it changes, and again under a newer
 * PoseStudio (whose helper may read more). In an isolated run (a script, a probe) the cache is
 * read and never written.
 *
 * THE CHOICES (choices()), what the Model picker lists:
 *  - every standard model, ready or "not downloaded" with the bytes still to fetch;
 *  - every file of the user's the helper read as a model, under its file name (or the "name" of
 *    its override, `<model>.json` beside it), with its family's settings — those families.json
 *    gives, else those of the standard model of its family, else the default — and the
 *    override's.
 *    A file that carries its text encoder and VAE runs as it is. One that does not takes the
 *    ones its override names, else those of the standard model of its family — ready when that
 *    model is downloaded — else it cannot run, and says why.
 * THE FILES THAT ARE NO MODELS (refusedFiles()): what the helper read and refused — a LoRA, a
 * text encoder or a VAE alone, a video model — with its reason, less the parts an override of
 * a model beside it names (a model's own text encoder is no refusal). The Model picker says how
 * many there are, so a file put in the folder is never simply missing from the list.
 *
 * QtCore only. GUI thread.
 */

#ifndef POSESTUDIO_ENHANCEMODELSTORE_H
#define POSESTUDIO_ENHANCEMODELSTORE_H

#include "enhancebackend.h"
#include "enhancemodels.h"

#include <QDateTime>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace pose {

/// What the helper read a file as.
struct EnhanceProbeResult {
    bool ok = false;          ///< a model PoseStudio can run
    QString family;           ///< the family the helper read it as ("SDXL", "Flux.2 klein")
    bool complete = false;    ///< carries its own text encoder and VAE
    bool diffusion = false;
    bool textEncoder = false;
    bool vae = false;
    QString error;            ///< why it is no model PoseStudio runs (when not ok)
};

/// A file of the user's folders the helper read and refused (see THE FILES THAT ARE NO MODELS).
struct EnhanceRefusedFile {
    QString path;
    QString reason;
};

/// One entry of the Model picker.
struct EnhanceModelChoice {
    QString key;              ///< "standard:<id>" for a standard model, else the file's path
    QString name;             ///< shown in the picker
    QString family;
    bool standard = false;
    QString manifestId;       ///< the standard model, or the one whose files it borrows
    bool ready = false;       ///< every file is here: it can run
    qint64 missingBytes = 0;  ///< what is still to be downloaded for it to run
    QString note;             ///< why it cannot run, or what it borrows
    EnhanceModel model;       ///< its files (the backend is left to the caller)
    EnhanceRecipe recipe;
};

class EnhanceModelStore {
public:
    /// The models folder's name (in the application's local data folder, by default).
    static constexpr const char* kFolderName = "AI Models";

    struct Folders {
        QString manifests;    ///< the shipped descriptions
        QString standard;     ///< THE MODELS FOLDER: where standard models are downloaded to
        QStringList user;     ///< the folders walked for the user's own models (the models folder first)
        QString probeCache;   ///< the probe results' file ("" = kept in memory only)
        QString probeStamp;   ///< results kept under another stamp are read again
    };

    /// The models folder when none is named: `QStandardPaths::AppLocalDataLocation/AI Models`.
    static QString defaultModelsFolder();

    /// The folders of this installation: the descriptions from `<app>/engines/enhance/models`
    /// (or POSESTUDIO_ENHANCE_MANIFESTS); THE MODELS FOLDER — POSESTUDIO_ENHANCE_MODELS_DIR, else
    /// @p modelsFolder, else defaultModelsFolder() — as the standard folder and the first user
    /// folder; then @p extra (without repeats).
    static Folders defaultFolders(const QString& modelsFolder, const QStringList& extra = QStringList());

    explicit EnhanceModelStore(Folders folders);

    const Folders& folders() const { return m_folders; }

    /// Reads the descriptions and the probe cache, and walks the user's folders.
    void refresh();

    const QVector<EnhanceManifest>& manifests() const { return m_manifests; }
    const EnhanceManifest* manifest(const QString& id) const;
    const EnhanceFamilies& families() const { return m_families; }
    /// What the last refresh could not read (a manifest refused, a folder missing), for the log.
    QStringList problems() const { return m_problems; }

    /// The path a standard model's file has (or will have) in the standard folder.
    QString standardFilePath(const EnhanceModelFile& file) const;
    /// What of @p manifest is still to be downloaded, in bytes (0 = installed).
    qint64 missingBytes(const EnhanceManifest& manifest) const;
    bool installed(const EnhanceManifest& manifest) const { return missingBytes(manifest) == 0; }

    /// The model files of the user's folders the last refresh found.
    QStringList userFiles() const { return m_userFiles; }
    /// Those of them the helper has not read as they are now.
    QStringList unprobedFiles() const;
    /// What the helper read @p file as. False when it has not read it as it is now.
    bool probeResult(const QString& file, EnhanceProbeResult& out) const;
    /// Records what the helper read @p file as (its size and date taken now).
    void setProbeResult(const QString& file, const EnhanceProbeResult& result);
    /// Writes the probe results of the files found to the cache file. Writes nothing in an
    /// isolated run, or with no cache file named; true then.
    bool saveProbeCache(QString* error) const;

    /// What the Model picker lists (see the file comment).
    QVector<EnhanceModelChoice> choices() const;
    /// The files the helper read and refused (see THE FILES THAT ARE NO MODELS), by file name.
    QVector<EnhanceRefusedFile> refusedFiles() const;

private:
    struct Probe {
        qint64 size = -1;
        qint64 modified = 0;  ///< ms since the epoch
        EnhanceProbeResult result;
    };

    void readDescriptions();
    void readProbeCache();
    void walkUserFolders();
    EnhanceModelChoice standardChoice(const EnhanceManifest& manifest) const;
    bool userChoice(const QString& file, const EnhanceProbeResult& result,
                    EnhanceModelChoice& out) const;
    /// Whether @p path is a standard model's file: at the models folder's top, under the name
    /// one of the manifests gives a file.
    bool isStandardFile(const QString& path) const;

    Folders m_folders;
    QVector<EnhanceManifest> m_manifests;
    EnhanceFamilies m_families;
    QStringList m_problems;
    QStringList m_userFiles;
    QHash<QString, Probe> m_probes;  ///< by clean path
};

} // namespace pose

#endif // POSESTUDIO_ENHANCEMODELSTORE_H
