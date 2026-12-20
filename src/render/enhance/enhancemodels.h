// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancemodels.h
 * @brief The AI Enhance models as DATA: a standard model's manifest, the settings a family of
 *        models is run with, and the overrides a user writes beside a model file of their own.
 *
 * New models appear every month; adding one must need no code (docs/AI_ENHANCE_PLAN.md). So a
 * model is described by files, read here:
 *
 *  - A MANIFEST (engines/enhance/models/<id>.json, shipped beside the helper): a standard model
 *    the application downloads on first use — its files, each with the URL it is fetched from
 *    (pinned to a commit of its repository), its SHA-256, its size and its license — and the
 *    RECIPE it is run with.
 *        {"format": "posestudio.enhance-model", "version": 1, "id": …, "name": …, "family": …,
 *         "about": …, "files": [{"role": "diffusion" | "textEncoder" | "vae", "name": …, "url": …,
 *         "sha256": …, "bytes": …, "license": …, "source": …}, …], "defaults": {recipe}}
 *  - THE FAMILIES (engines/enhance/models/families.json): the recipe a model of the user's own is
 *    run with, by the family the helper reads it as ("SDXL", "SD 1.x", "Flux"), and a "default".
 *  - AN OVERRIDE beside a model of the user's own (`<model>.json` next to `<model>.gguf`): any of
 *    a recipe's keys, flat; an optional "name" for the Model picker; and optional "textEncoder"
 *    and "vae", files (relative to the model's folder) to run a model that carries neither with.
 *
 * A RECIPE: {"recipe": "edit" | "img2img", "steps", "cfg", "sampler", "prompt", "negative",
 * "negativeCfg", "denoise": [low, high] (what Strength 0 and 100 map to), "strength" (the
 * default, 0-100), "maxPixels", "flashAttention", "closeups"}.
 *
 * THE NEGATIVE PROMPT counts only in a run with guidance (cfg above 1: the runtime encodes it for
 * nothing else). A model run at cfg 1 — a distilled one, as the standard model is — may name
 * "negativeCfg": the guidance a run is given when a negative prompt is there (the standard
 * model: 1.5, measured — the negative then takes the blemishes and spots the pass adds off a
 * face, at about twice the time). Without it, such a model's negative prompt has no effect.
 *
 * THE CLOSE-UPS (2026-12-13): {"hand": <prompt>, "foot": <prompt>, "denoise": [low, high],
 * "size": <pixels>} — after the whole picture, each hand and foot in view is cropped from the
 * render, enlarged to size × size, run with its own prompt at a denoise mapped from the
 * Strength, and laid into the result over that part's own flesh (enhancestage.h). A recipe
 * without them makes no close-ups. And THE FACE (2026-12-16): "face": <prompt>, "faceDenoise":
 * [low, high] (the face's own range: a face changes character at a denoise a hand takes in its
 * stride; without one, the hands' and feet's) — run only where the user asks for it (the AI
 * Enhance tab's own checkbox, off by default).
 *
 * A LORA'S SETTINGS (2026-12-13), beside a LoRA in the models folder (`<lora>.json` next to
 * `<lora>.safetensors`), all optional: {"name": <the LoRA pickers' name for it>, "triggerWords":
 * <the words its prompt needs, as its author gives them>, "weight": <the weight it is chosen at,
 * in percent, 0-150: 80 for an author's 0.8>}.
 *
 * Every reader is strict: a field of the wrong kind or out of range refuses the file, with the
 * field named — a manifest is what gigabytes are downloaded from. A file of a HIGHER version is
 * refused as made for a newer PoseStudio. QtCore only.
 */

#ifndef POSESTUDIO_ENHANCEMODELS_H
#define POSESTUDIO_ENHANCEMODELS_H

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace pose {

/// How a model is run (see the file comment).
struct EnhanceRecipe {
    QString recipe = QStringLiteral("edit");
    int     steps = 8;
    double  cfg = 1.0;
    QString sampler = QStringLiteral("euler");
    QString prompt;
    QString negative;
    double  denoiseLow = 0.4;   ///< what Strength 0 maps to
    double  denoiseHigh = 0.8;  ///< what Strength 100 maps to
    int     strength = 50;      ///< the default Strength
    qint64  maxPixels = 1048576;
    bool    flashAttention = true;
    /// The guidance a run with a negative prompt is given when cfg is 1 (0: none — the negative
    /// prompt has no effect on such a model). See the file comment.
    double  negativeCfg = 0.0;
    // The close-ups (the file comment). No prompts: no close-ups.
    QString closeupHand;
    QString closeupFoot;
    QString closeupFace;              ///< (no prompt: no face close-up)
    double  closeupDenoiseLow = 0.4;
    double  closeupDenoiseHigh = 0.6;
    double  closeupFaceDenoiseLow = -1.0;  ///< the face's own range (negative: the close-ups')
    double  closeupFaceDenoiseHigh = -1.0;
    int     closeupSize = 512;

    /// The denoise a Strength of @p strength (0-100, clamped) runs at: low to high, in proportion.
    double denoiseFor(int strength) const;
    /// A close-up's denoise at @p strength, likewise.
    double closeupDenoiseFor(int strength) const;
    /// The face close-up's denoise at @p strength: its own range, else the close-ups'.
    double closeupFaceDenoiseFor(int strength) const;
    /// Whether this model makes close-ups of hands and feet.
    bool hasCloseups() const { return !closeupHand.isEmpty() || !closeupFoot.isEmpty(); }
    /// Whether this model makes a close-up of the face.
    bool hasFaceCloseup() const { return !closeupFace.isEmpty(); }
    /// Whether a negative prompt has an effect on this model (a run with guidance).
    bool negativeTakesEffect() const { return cfg > 1.0 || negativeCfg > 1.0; }
    /// The guidance a run is given: cfg, or negativeCfg for a run with @p negativePrompt on a model run
    /// at cfg 1.
    double cfgFor(const QString& negativePrompt) const {
        return (cfg <= 1.0 && negativeCfg > 1.0 && !negativePrompt.trimmed().isEmpty()) ? negativeCfg : cfg;
    }
};

/// One file of a standard model.
struct EnhanceModelFile {
    QString role;       ///< "diffusion", "textEncoder" or "vae"
    QString name;       ///< the file's name, in the models folder's folder of its role
    QString url;
    QString sha256;     ///< 64 lower-case hex digits
    qint64  bytes = 0;
    QString license;    ///< an SPDX identifier
    QString source;     ///< the page the file comes from (for the first-use dialog)
};

/// A standard model.
struct EnhanceManifest {
    QString id;
    QString name;
    QString family;
    QString about;
    QVector<EnhanceModelFile> files;
    EnhanceRecipe defaults;

    /// The file of @p role, or null.
    const EnhanceModelFile* file(const QString& role) const;
    qint64 totalBytes() const;
};

/// The recipes of the user's own models, by family.
struct EnhanceFamilies {
    QHash<QString, EnhanceRecipe> byFamily;
    EnhanceRecipe fallback;

    /// The recipe of @p family, or the default.
    EnhanceRecipe recipeFor(const QString& family) const;
};

/// What an override file says besides a recipe's keys.
struct EnhanceOverride {
    QString name;         ///< the Model picker's name for the model ("" = its file's)
    QString textEncoder;  ///< a text encoder to run it with, relative to the model's folder
    QString vae;          ///< a VAE to run it with, relative to the model's folder
};

/// What a LoRA's settings file says (see the file comment).
struct EnhanceLoraSettings {
    QString name;         ///< the LoRA pickers' name for it ("" = its file's)
    QString triggerWords; ///< the words its prompt needs ("" = none said)
    int     weight = 100; ///< the weight it is chosen at, in percent
};

/// The most a LoRA's weight may be set to, in percent (and the least: 0).
inline constexpr int kMostLoraWeightPercent = 150;

/// THE MODELS FOLDER'S LAYOUT (2026-12-13, at the user's word: "follow what ComfyUI does as for
/// the file locations"): the folders of a ComfyUI models folder, so that one folder may serve both.
/// A model of the user's goes in `checkpoints` (a whole checkpoint) or `diffusion_models` (a
/// diffusion model alone), a LoRA in `loras`; a standard model's files are downloaded into the
/// folder of their role — `diffusion_models`, `text_encoders`, `vae`. `unet` and `clip`, ComfyUI's
/// earlier names for `diffusion_models` and `text_encoders`, are read as those.
namespace EnhanceFolder {
inline constexpr const char* kCheckpoints = "checkpoints";
inline constexpr const char* kDiffusionModels = "diffusion_models";
inline constexpr const char* kLoras = "loras";
inline constexpr const char* kTextEncoders = "text_encoders";
inline constexpr const char* kVae = "vae";
inline constexpr const char* kUnet = "unet";  ///< ComfyUI's earlier name for diffusion_models
inline constexpr const char* kClip = "clip";  ///< ... and for text_encoders
} // namespace EnhanceFolder

/// The folders, inside the models folder, a standard model's file of @p role is looked for in:
/// the first is where it is downloaded to, the others ComfyUI's earlier names for it. Empty for a
/// role this reader does not know.
QStringList enhanceRoleFolders(const QString& role);
/// Where a standard model's @p file is downloaded to, in @p modelsFolder (see the layout above).
QString enhanceDownloadPath(const QString& modelsFolder, const EnhanceModelFile& file);
/// A file size as a person reads it ("4.8 GB", "168 MB"; binary units): the one wording of a model's size, for
/// the lists, the download dialog and the downloader's messages.
QString enhanceSizeText(qint64 bytes);

/// Reads a manifest. False, with @p error naming what is wrong, for one this reader refuses.
bool readEnhanceManifest(const QByteArray& json, EnhanceManifest& out, QString* error);
/// Reads the families file.
bool readEnhanceFamilies(const QByteArray& json, EnhanceFamilies& out, QString* error);
/// Applies an override file to @p recipe (only the keys it has) and gives what else it says.
bool applyEnhanceOverride(const QByteArray& json, EnhanceRecipe& recipe, EnhanceOverride* extra,
                          QString* error);
/// Reads a LoRA's settings file (keys it does not know are passed over).
bool readEnhanceLoraSettings(const QByteArray& json, EnhanceLoraSettings& out, QString* error);

} // namespace pose

#endif // POSESTUDIO_ENHANCEMODELS_H
