// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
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
 *    where all models are stored including the default one"), LAID OUT AS A COMFYUI MODELS FOLDER
 *    IS (2026-12-13, at the user's word: "follow what ComfyUI does as for the file locations";
 *    enhancemodels.h's EnhanceFolder), so that one folder may serve both: the user's models in
 *    `checkpoints` (whole checkpoints) and `diffusion_models` (diffusion models alone; `unet`, its
 *    earlier name, is read too), each walked four folders deep (`.gguf`, `.safetensors`; hidden
 *    names — a leading dot — passed over, as the library browsers pass them over); the user's
 *    LoRAs in `loras`; and a standard model's files, which the downloader (enhancedownloader.h)
 *    puts in the folder of their role — `diffusion_models`, `text_encoders`, `vae`. By default
 *    `QStandardPaths::AppLocalDataLocation/AI Models` (defaultModelsFolder()): not roaming, not
 *    Documents — models are gigabytes, and a Documents folder is often a synced one; Preferences
 *    > Assets names another (PREF_ENHANCE_MODELS_FOLDER) — ComfyUI's own models folder, if the
 *    user likes — and POSESTUDIO_ENHANCE_MODELS_DIR another for a run. It is Folders::standard;
 *    its model folders are Folders::user.
 *  - A file in the folder of its role that bears the name of a standard model's file IS that
 *    file, and no model of the user's (it is never read as one). A standard model's file found AT
 *    THE FOLDER'S TOP — where PoseStudio downloaded it before the layout — is read there too, and
 *    moveStandardFilesIntoPlace() moves it into the folder of its role (the application does, the
 *    first time it reads the folder).
 *  - Any other model file at the folder's top is in no folder that is read: strayFiles() names
 *    them, so the Model picker can say where they go (the place for the user's own models before
 *    the layout).
 *  - Folders::user may name more folders walked the same way (the check tools', a scripted
 *    run's POSESTUDIO_ENHANCE_USER_DIRS); the application names none.
 *  - THE LORAS FOLDER (Folders::loras, 2026-12-13): `<the models folder>/loras`
 *    (kLorasFolderName), walked as the model folders are — the LoRA pickers list what is in it, the
 *    Model picker never does.
 *
 * A STANDARD MODEL is installed when every file of its manifest is in the models folder — the
 * folder of its part, or the folder's top, where earlier versions downloaded to — AT ITS SIZE. Its checksum is checked once, by the downloader, before the file takes its name; a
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
 *  - every file of the user's model folders the helper read as a model, under its file name (or the "name" of
 *    its override, `<model>.json` beside it), with its family's settings — those families.json
 *    gives, else those of the standard model of its family, else the default — and the
 *    override's.
 *    A file that carries its text encoder and VAE runs as it is. One that does not takes the
 *    ones its override names, else those of the standard model of its family — ready when that
 *    model is downloaded — else it cannot run, and says why.
 * THE FILES THAT ARE NO MODELS (refusedFiles()): what the helper read and refused — a text
 * encoder or a VAE alone, a video model, and a LoRA put among the models ("put it in the loras
 * folder") — with its reason, less the parts an override of a model beside it names (a model's own
 * text encoder is no refusal). The Model picker says how many there are, so a file put in the
 * folder is never simply missing from the list. In the same way refusedLoraFiles() says what of
 * the loras folder is no LoRA.
 *
 * THE LORAS (loras(), 2026-12-13): every file of the loras folder the helper read as a LoRA, under its
 * file name (or the "name" of its settings file, `<lora>.json` beside it: enhancemodels.h), with
 * the trigger words and the weight that file gives. WHICH MODEL A LORA FITS (loraFit()) is read
 * from the sizes of its layers (the helper's shapes: engines/enhance/modelfile.h): it fits a model
 * that has nearly every one of them (kLoraFitShare), and is for another model when it does not —
 * an SDXL LoRA is no LoRA of FLUX.2 klein's, nor one of the 9B klein of the 4B. To know a STANDARD
 * model's sizes, its diffusion file is read by the helper too, once it is downloaded
 * (standardFiles(): read and cached as the user's files are, never listed as a model of theirs).
 * A LoRA whose sizes, or whose model's, are not known yet is not refused: it is said to be unknown.
 *
 * QtCore only. GUI thread.
 */

#ifndef POSESTUDIO_ENHANCEMODELSTORE_H
#define POSESTUDIO_ENHANCEMODELSTORE_H

#include "enhancebackend.h"
#include "enhancemodels.h"


#include <QHash>
#include <QPair>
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
    /// The helper never answered for it — it died reading it, or took too long: no model for this
    /// run (it is not asked again and again), and not written to the cache — what stopped the
    /// reading may have been the moment's (a card another program had filled, a disk that was
    /// busy), and kept, a good model stayed "no model" until the next version of PoseStudio.
    bool unfinished = false;
    /// It is a LoRA (no model: ok is false), listed by loras().
    bool lora = false;
    /// The sizes of its layers, (outputs, inputs), distinct and sorted: a model's diffusion
    /// layers, a LoRA's changed ones (the helper's `shapes`). Empty when not said.
    QVector<QPair<qint64, qint64>> shapes;
};

/// A LoRA of the user's folders (see THE LORAS).
struct EnhanceLoraChoice {
    QString key;           ///< the file's clean path
    QString name;          ///< shown in the LoRA pickers
    QString triggerWords;  ///< the words its prompt needs, as its settings file gives them
    int     weight = 100;  ///< the weight it is chosen at, in percent
    QString note;          ///< a settings file that could not be read
    QVector<QPair<qint64, qint64>> shapes;
};

/// Whether a LoRA fits a model (EnhanceModelStore::loraFit).
struct EnhanceLoraFit {
    enum class Verdict {
        Fits,       ///< the model has nearly every layer size the LoRA changes
        Unknown,    ///< the LoRA's sizes, or the model's, are not known: it may be used
        DoesNotFit, ///< made for another model: it is left out of a run with this one
    };
    Verdict verdict = Verdict::Unknown;
    QString note;  ///< why, for a person (empty when it fits)

    bool usable() const { return verdict != Verdict::DoesNotFit; }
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
    /// The LoRAs' folder, inside the models folder (enhancemodels.h's layout).
    static constexpr const char* kLorasFolderName = EnhanceFolder::kLoras;

    struct Folders {
        QString manifests;    ///< the shipped descriptions
        QString standard;     ///< THE MODELS FOLDER (its standard models in the folders of their roles)
        QStringList user;     ///< the folders walked for the user's own models (its checkpoints, …)
        QString loras;        ///< its loras folder ("" = none): the LoRA pickers' files
        QString probeCache;   ///< the probe results' file ("" = kept in memory only)
        QString probeStamp;   ///< results kept under another stamp are read again
    };

    /// The models folder when none is named: `QStandardPaths::AppLocalDataLocation/AI Models`.
    static QString defaultModelsFolder();

    /// The folders of this installation: the descriptions from `<app>/engines/enhance/models`
    /// (or POSESTUDIO_ENHANCE_MANIFESTS); THE MODELS FOLDER — POSESTUDIO_ENHANCE_MODELS_DIR, else
    /// @p modelsFolder, else defaultModelsFolder() — as the standard folder, its `checkpoints`,
    /// `diffusion_models` and `unet` as the user folders, then @p extra (without repeats), and its
    /// `loras` as the LoRAs' folder.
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

    /// The path a standard model's file has (or will have) in the models folder: the first of the
    /// folders of its role it is in at its size, else at the folder's top (as downloaded before
    /// the layout), else where it is downloaded to.
    QString standardFilePath(const EnhanceModelFile& file) const;
    /// Moves every standard model's file found at the models folder's top, at its size, into the
    /// folder of its role, where none of that name is (see THE FOLDERS). @p moved gets their new
    /// paths, @p failed what could not be moved and why. Never in an isolated run: it moves nothing
    /// there and returns 0.
    int moveStandardFilesIntoPlace(QStringList* moved = nullptr, QStringList* failed = nullptr) const;
    /// What of @p manifest is still to be downloaded, in bytes (0 = installed).
    qint64 missingBytes(const EnhanceManifest& manifest) const;
    bool installed(const EnhanceManifest& manifest) const { return missingBytes(manifest) == 0; }

    /// The model files of the user's folders the last refresh found (the loras folder's are not).
    QStringList userFiles() const { return m_userFiles; }
    /// The files of the loras folder the last refresh found.
    QStringList loraFiles() const { return m_loraFiles; }
    /// The model files at the models folder's top that are no standard model's: in no folder that
    /// is read (see THE FOLDERS), by file name. Never read by the helper.
    QStringList strayFiles() const { return m_strayFiles; }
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
    /// The LoRAs of the user's folders (see THE LORAS), by file name.
    QVector<EnhanceLoraChoice> loras() const;
    /// Whether @p lora fits @p model (see THE LORAS).
    EnhanceLoraFit loraFit(const EnhanceLoraChoice& lora, const EnhanceModelChoice& model) const;
    /// The share of a LoRA's layer sizes a model must have for it to fit.
    static constexpr double kLoraFitShare = 0.9;
    /// The standard models' diffusion files that are downloaded: read by the helper for their
    /// layers' sizes (see THE LORAS).
    QStringList standardFiles() const { return m_standardFiles; }
    /// The files the helper read and refused (see THE FILES THAT ARE NO MODELS), by file name.
    QVector<EnhanceRefusedFile> refusedFiles() const;
    /// The files of the loras folder that are no LoRA, each with why, by file name.
    QVector<EnhanceRefusedFile> refusedLoraFiles() const;

private:
    struct Probe {
        qint64 size = -1;
        qint64 modified = 0;  ///< ms since the epoch
        EnhanceProbeResult result;
    };

    void readDescriptions();
    void readProbeCache();
    void walkUserFolders();
    /// The model files under @p root, kMostDepth deep, hidden names passed over, the folder
    /// @p skip not gone into, appended to @p out once each.
    void walkFolder(const QString& root, const QString& skip, bool standardTop, QStringList& out);
    void findStandardFiles();
    EnhanceModelChoice standardChoice(const EnhanceManifest& manifest) const;
    bool userChoice(const QString& file, const EnhanceProbeResult& result,
                    EnhanceModelChoice& out) const;
    /// Whether @p path is a standard model's file: under the name one of the manifests gives a
    /// file, in a folder of that file's role or at the models folder's top.
    bool isStandardFile(const QString& path) const;
    /// The places a standard model's @p file may be: the folders of its role, then the top.
    QStringList standardFileCandidates(const EnhanceModelFile& file) const;

    Folders m_folders;
    QVector<EnhanceManifest> m_manifests;
    EnhanceFamilies m_families;
    QStringList m_problems;
    QStringList m_userFiles;
    QStringList m_loraFiles;         ///< the loras folder's files (loraFiles())
    QStringList m_strayFiles;        ///< model files at the models folder's top (strayFiles())
    QStringList m_standardFiles;     ///< the downloaded standard diffusion files (standardFiles())
    QHash<QString, Probe> m_probes;  ///< by clean path
};

} // namespace pose

#endif // POSESTUDIO_ENHANCEMODELSTORE_H
