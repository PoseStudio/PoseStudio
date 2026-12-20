// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancemodels.cpp
 * @brief Reading the AI Enhance model descriptions (see enhancemodels.h).
 */

#include "enhancemodels.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace pose {

namespace {

constexpr int kManifestVersion = 1;
constexpr int kFamiliesVersion = 1;
constexpr const char* kManifestFormat = "posestudio.enhance-model";
constexpr const char* kFamiliesFormat = "posestudio.enhance-families";

// The ranges a recipe's values are held to. Wider than any model needs, narrow enough that a
// typing slip (a cfg of 500, a maxPixels of 64) is refused with its name rather than run.
constexpr int kMostSteps = 200;
constexpr double kMostCfg = 50.0;
constexpr qint64 kLeastPixels = 64 * 64;
constexpr qint64 kMostPixels = 4096 * 4096;
// A model file is a few megabytes to a few tens of gigabytes.
constexpr qint64 kMostFileBytes = qint64(1) << 40;

bool setError(QString* error, const QString& message)
{
    if (error != nullptr)
        *error = message;
    return false;
}

bool parseObject(const QByteArray& json, QJsonObject& out, QString* error)
{
    QJsonParseError parse{};
    const QJsonDocument document = QJsonDocument::fromJson(json, &parse);
    if (parse.error != QJsonParseError::NoError)
        return setError(error, QStringLiteral("not JSON (%1 at byte %2)")
                                   .arg(parse.errorString())
                                   .arg(parse.offset));
    if (!document.isObject())
        return setError(error, QStringLiteral("not a JSON object"));
    out = document.object();
    return true;
}

/// The marker and the version of a file of @p format. A higher version is a newer PoseStudio's.
bool checkFormat(const QJsonObject& object, const char* format, int version, QString* error)
{
    if (object.value(QStringLiteral("format")).toString() != QLatin1String(format))
        return setError(error, QStringLiteral("not a %1 file (its \"format\" is not \"%1\")")
                                   .arg(QLatin1String(format)));
    const QJsonValue value = object.value(QStringLiteral("version"));
    if (!value.isDouble() || value.toDouble() != std::floor(value.toDouble())
        || value.toDouble() < 1)
        return setError(error, QStringLiteral("\"version\" is not a whole number of 1 or more"));
    if (value.toDouble() > version)
        return setError(error, QStringLiteral("made for a newer PoseStudio (version %1; this one "
                                              "reads version %2)")
                                   .arg(value.toDouble())
                                   .arg(version));
    return true;
}

bool readString(const QJsonObject& object, const QString& key, QString& out, bool required,
                QString* error)
{
    const QJsonValue value = object.value(key);
    if (value.isUndefined()) {
        if (required)
            return setError(error, QStringLiteral("\"%1\" is missing").arg(key));
        return true;
    }
    if (!value.isString())
        return setError(error, QStringLiteral("\"%1\" is not text").arg(key));
    out = value.toString();
    if (required && out.trimmed().isEmpty())
        return setError(error, QStringLiteral("\"%1\" is empty").arg(key));
    return true;
}

bool readWhole(const QJsonObject& object, const QString& key, qint64 least, qint64 most,
               qint64& out, QString* error)
{
    const QJsonValue value = object.value(key);
    if (value.isUndefined())
        return true;
    const double number = value.toDouble();
    if (!value.isDouble() || !std::isfinite(number) || number != std::floor(number))
        return setError(error, QStringLiteral("\"%1\" is not a whole number").arg(key));
    if (number < double(least) || number > double(most))
        return setError(error, QStringLiteral("\"%1\" is %2, outside %3 to %4")
                                   .arg(key)
                                   .arg(number)
                                   .arg(least)
                                   .arg(most));
    out = qint64(number);
    return true;
}

bool readNumber(const QJsonObject& object, const QString& key, double least, double most,
                double& out, QString* error)
{
    const QJsonValue value = object.value(key);
    if (value.isUndefined())
        return true;
    const double number = value.toDouble();
    if (!value.isDouble() || !std::isfinite(number))
        return setError(error, QStringLiteral("\"%1\" is not a number").arg(key));
    if (number < least || number > most)
        return setError(error, QStringLiteral("\"%1\" is %2, outside %3 to %4")
                                   .arg(key)
                                   .arg(number)
                                   .arg(least)
                                   .arg(most));
    out = number;
    return true;
}

bool prefixed(QString* error, const QString& where)
{
    if (error != nullptr && !error->isEmpty())
        *error = where + QStringLiteral(": ") + *error;
    return false;
}

/// The recipe keys @p object has, applied over @p recipe. Keys it does not know are passed over
/// (a newer file may carry more).
bool readRecipe(const QJsonObject& object, EnhanceRecipe& recipe, QString* error)
{
    EnhanceRecipe out = recipe;

    if (!readString(object, QStringLiteral("recipe"), out.recipe, false, error))
        return false;
    if (out.recipe != QLatin1String("edit") && out.recipe != QLatin1String("img2img"))
        return setError(error, QStringLiteral("\"recipe\" is \"%1\": it is \"edit\" or \"img2img\"")
                                   .arg(out.recipe));

    qint64 steps = out.steps;
    if (!readWhole(object, QStringLiteral("steps"), 1, kMostSteps, steps, error))
        return false;
    out.steps = int(steps);

    if (!readNumber(object, QStringLiteral("cfg"), 0.0, kMostCfg, out.cfg, error)
        || !readNumber(object, QStringLiteral("negativeCfg"), 0.0, kMostCfg, out.negativeCfg, error))
        return false;

    if (!readString(object, QStringLiteral("sampler"), out.sampler, false, error))
        return false;
    static const QRegularExpression samplerName(QStringLiteral("^[a-z0-9_+]{1,32}$"));
    if (!samplerName.match(out.sampler).hasMatch())
        return setError(error, QStringLiteral("\"sampler\" is \"%1\", not a sampler's name")
                                   .arg(out.sampler));

    if (!readString(object, QStringLiteral("prompt"), out.prompt, false, error)
        || !readString(object, QStringLiteral("negative"), out.negative, false, error))
        return false;

    const QJsonValue denoise = object.value(QStringLiteral("denoise"));
    if (!denoise.isUndefined()) {
        const QJsonArray range = denoise.toArray();
        if (!denoise.isArray() || range.size() != 2 || !range.at(0).isDouble()
            || !range.at(1).isDouble())
            return setError(error, QStringLiteral("\"denoise\" is not a pair of numbers"));
        const double low = range.at(0).toDouble();
        const double high = range.at(1).toDouble();
        if (!(low > 0.0) || !(high <= 1.0) || !(low <= high))
            return setError(error, QStringLiteral("\"denoise\" is [%1, %2]: both are over 0 and "
                                                  "at most 1, the first no larger")
                                       .arg(low)
                                       .arg(high));
        out.denoiseLow = low;
        out.denoiseHigh = high;
    }

    qint64 strength = out.strength;
    if (!readWhole(object, QStringLiteral("strength"), 0, 100, strength, error))
        return false;
    out.strength = int(strength);

    if (!readWhole(object, QStringLiteral("maxPixels"), kLeastPixels, kMostPixels, out.maxPixels,
                   error))
        return false;

    const QJsonValue flash = object.value(QStringLiteral("flashAttention"));
    if (!flash.isUndefined()) {
        if (!flash.isBool())
            return setError(error, QStringLiteral("\"flashAttention\" is not true or false"));
        out.flashAttention = flash.toBool();
    }

    const QJsonValue closeups = object.value(QStringLiteral("closeups"));
    if (!closeups.isUndefined()) {
        if (!closeups.isObject())
            return setError(error, QStringLiteral("\"closeups\" is not an object"));
        const QJsonObject c = closeups.toObject();
        if (!readString(c, QStringLiteral("hand"), out.closeupHand, false, error)
            || !readString(c, QStringLiteral("foot"), out.closeupFoot, false, error)
            || !readString(c, QStringLiteral("face"), out.closeupFace, false, error))
            return prefixed(error, QStringLiteral("\"closeups\""));
        // A [low, high] denoise pair of the close-ups' (key "denoise" or "faceDenoise").
        const auto readRange = [&](const QString& key, double& lowOut, double& highOut) {
            const QJsonValue range = c.value(key);
            if (range.isUndefined())
                return true;
            const QJsonArray pair = range.toArray();
            if (!range.isArray() || pair.size() != 2 || !pair.at(0).isDouble() || !pair.at(1).isDouble())
                return setError(error, QStringLiteral("\"closeups\": \"%1\" is not a pair of numbers").arg(key));
            const double low = pair.at(0).toDouble();
            const double high = pair.at(1).toDouble();
            if (!(low > 0.0) || !(high <= 1.0) || !(low <= high))
                return setError(error, QStringLiteral("\"closeups\": \"%1\" is [%2, %3]: both are over 0 "
                                                      "and at most 1, the first no larger")
                                           .arg(key)
                                           .arg(low)
                                           .arg(high));
            lowOut = low;
            highOut = high;
            return true;
        };
        if (!readRange(QStringLiteral("denoise"), out.closeupDenoiseLow, out.closeupDenoiseHigh)
            || !readRange(QStringLiteral("faceDenoise"), out.closeupFaceDenoiseLow, out.closeupFaceDenoiseHigh))
            return false;
        qint64 size = out.closeupSize;
        if (!readWhole(c, QStringLiteral("size"), 256, 1536, size, error))
            return prefixed(error, QStringLiteral("\"closeups\""));
        if (size % 16 != 0)
            return setError(error, QStringLiteral("\"closeups\": \"size\" is %1, not a multiple of 16").arg(size));
        out.closeupSize = int(size);
    }

    recipe = out;
    return true;
}

/// A plain file name: no folder in it, nothing a file system refuses or reads as a place.
bool plainFileName(const QString& name)
{
    if (name.isEmpty() || name.size() > 200 || name.startsWith(QLatin1Char('.'))
        || name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))
        return false;
    static const QString forbidden = QStringLiteral("/\\:*?\"<>|");
    for (const QChar c : name) {
        if (c.unicode() < 32 || forbidden.contains(c))
            return false;
    }
    return true;
}

bool readFile(const QJsonObject& object, EnhanceModelFile& file, QString* error)
{
    if (!readString(object, QStringLiteral("role"), file.role, true, error)
        || !readString(object, QStringLiteral("name"), file.name, true, error)
        || !readString(object, QStringLiteral("url"), file.url, true, error)
        || !readString(object, QStringLiteral("sha256"), file.sha256, true, error)
        || !readString(object, QStringLiteral("license"), file.license, true, error)
        || !readString(object, QStringLiteral("source"), file.source, false, error))
        return false;
    if (file.role != QLatin1String("diffusion") && file.role != QLatin1String("textEncoder")
        && file.role != QLatin1String("vae"))
        return setError(error, QStringLiteral("\"role\" is \"%1\": it is \"diffusion\", "
                                              "\"textEncoder\" or \"vae\"")
                                   .arg(file.role));
    if (!plainFileName(file.name))
        return setError(error, QStringLiteral("\"name\" \"%1\" is not a plain file name")
                                   .arg(file.name));
    if (!file.url.startsWith(QLatin1String("https://"))
        && !file.url.startsWith(QLatin1String("http://")))
        return setError(error, QStringLiteral("\"url\" is not an http or https address"));
    file.sha256 = file.sha256.toLower();
    static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{64}$"));
    if (!hex.match(file.sha256).hasMatch())
        return setError(error, QStringLiteral("\"sha256\" is not 64 hexadecimal digits"));
    if (object.value(QStringLiteral("bytes")).isUndefined())
        return setError(error, QStringLiteral("\"bytes\" is missing"));
    return readWhole(object, QStringLiteral("bytes"), 1, kMostFileBytes, file.bytes, error);
}

} // namespace

double EnhanceRecipe::denoiseFor(int strengthValue) const
{
    const double share = std::clamp(strengthValue, 0, 100) / 100.0;
    return denoiseLow + (denoiseHigh - denoiseLow) * share;
}

double EnhanceRecipe::closeupDenoiseFor(int strengthValue) const
{
    const double share = std::clamp(strengthValue, 0, 100) / 100.0;
    return closeupDenoiseLow + (closeupDenoiseHigh - closeupDenoiseLow) * share;
}

double EnhanceRecipe::closeupFaceDenoiseFor(int strengthValue) const
{
    if (closeupFaceDenoiseLow <= 0.0)
        return closeupDenoiseFor(strengthValue);
    const double share = std::clamp(strengthValue, 0, 100) / 100.0;
    return closeupFaceDenoiseLow + (closeupFaceDenoiseHigh - closeupFaceDenoiseLow) * share;
}

const EnhanceModelFile* EnhanceManifest::file(const QString& role) const
{
    for (const EnhanceModelFile& f : files) {
        if (f.role == role)
            return &f;
    }
    return nullptr;
}

qint64 EnhanceManifest::totalBytes() const
{
    qint64 total = 0;
    for (const EnhanceModelFile& f : files)
        total += f.bytes;
    return total;
}

EnhanceRecipe EnhanceFamilies::recipeFor(const QString& family) const
{
    const auto found = byFamily.constFind(family);
    return found != byFamily.constEnd() ? found.value() : fallback;
}

bool readEnhanceManifest(const QByteArray& json, EnhanceManifest& out, QString* error)
{
    QJsonObject object;
    if (!parseObject(json, object, error) || !checkFormat(object, kManifestFormat, kManifestVersion,
                                                          error))
        return false;

    EnhanceManifest manifest;
    if (!readString(object, QStringLiteral("id"), manifest.id, true, error)
        || !readString(object, QStringLiteral("name"), manifest.name, true, error)
        || !readString(object, QStringLiteral("family"), manifest.family, true, error)
        || !readString(object, QStringLiteral("about"), manifest.about, false, error))
        return false;
    static const QRegularExpression idPattern(QStringLiteral("^[a-z0-9][a-z0-9._-]{0,63}$"));
    if (!idPattern.match(manifest.id).hasMatch())
        return setError(error, QStringLiteral("\"id\" \"%1\" is not lower-case letters, digits, "
                                              "dots, dashes and underscores")
                                   .arg(manifest.id));

    const QJsonValue files = object.value(QStringLiteral("files"));
    if (!files.isArray() || files.toArray().isEmpty())
        return setError(error, QStringLiteral("\"files\" is not a list of files"));
    QSet<QString> roles;
    QSet<QString> names;
    const QJsonArray list = files.toArray();
    for (int i = 0; i < list.size(); ++i) {
        if (!list.at(i).isObject())
            return setError(error, QStringLiteral("files[%1] is not an object").arg(i));
        EnhanceModelFile file;
        if (!readFile(list.at(i).toObject(), file, error))
            return prefixed(error, QStringLiteral("files[%1]").arg(i));
        if (roles.contains(file.role))
            return setError(error, QStringLiteral("two files are the \"%1\"").arg(file.role));
        if (names.contains(file.name.toLower()))
            return setError(error, QStringLiteral("two files are named \"%1\"").arg(file.name));
        roles.insert(file.role);
        names.insert(file.name.toLower());
        manifest.files.push_back(file);
    }
    if (!roles.contains(QStringLiteral("diffusion")))
        return setError(error, QStringLiteral("no file is the \"diffusion\" model"));

    const QJsonValue defaults = object.value(QStringLiteral("defaults"));
    if (!defaults.isObject())
        return setError(error, QStringLiteral("\"defaults\" is missing"));
    if (!readRecipe(defaults.toObject(), manifest.defaults, error))
        return prefixed(error, QStringLiteral("defaults"));

    out = manifest;
    return true;
}

bool readEnhanceFamilies(const QByteArray& json, EnhanceFamilies& out, QString* error)
{
    QJsonObject object;
    if (!parseObject(json, object, error) || !checkFormat(object, kFamiliesFormat, kFamiliesVersion,
                                                          error))
        return false;

    EnhanceFamilies families;
    const QJsonValue fallback = object.value(QStringLiteral("default"));
    if (!fallback.isObject())
        return setError(error, QStringLiteral("\"default\" is missing"));
    if (!readRecipe(fallback.toObject(), families.fallback, error))
        return prefixed(error, QStringLiteral("default"));

    const QJsonValue byFamily = object.value(QStringLiteral("families"));
    if (!byFamily.isUndefined() && !byFamily.isObject())
        return setError(error, QStringLiteral("\"families\" is not an object"));
    const QJsonObject table = byFamily.toObject();
    for (auto it = table.constBegin(); it != table.constEnd(); ++it) {
        if (!it.value().isObject())
            return setError(error, QStringLiteral("families \"%1\" is not an object").arg(it.key()));
        // A family's recipe is the default with the keys it names.
        EnhanceRecipe recipe = families.fallback;
        if (!readRecipe(it.value().toObject(), recipe, error))
            return prefixed(error, QStringLiteral("families \"%1\"").arg(it.key()));
        families.byFamily.insert(it.key(), recipe);
    }

    out = families;
    return true;
}

bool applyEnhanceOverride(const QByteArray& json, EnhanceRecipe& recipe, EnhanceOverride* extra,
                          QString* error)
{
    QJsonObject object;
    if (!parseObject(json, object, error))
        return false;
    EnhanceOverride said;
    if (!readString(object, QStringLiteral("name"), said.name, false, error)
        || !readString(object, QStringLiteral("textEncoder"), said.textEncoder, false, error)
        || !readString(object, QStringLiteral("vae"), said.vae, false, error))
        return false;
    EnhanceRecipe out = recipe;
    if (!readRecipe(object, out, error))
        return false;
    recipe = out;
    if (extra != nullptr) {
        said.name = said.name.trimmed();
        *extra = said;
    }
    return true;
}

bool readEnhanceLoraSettings(const QByteArray& json, EnhanceLoraSettings& out, QString* error)
{
    QJsonObject object;
    if (!parseObject(json, object, error))
        return false;
    EnhanceLoraSettings said;
    qint64 weight = said.weight;
    if (!readString(object, QStringLiteral("name"), said.name, false, error)
        || !readString(object, QStringLiteral("triggerWords"), said.triggerWords, false, error)
        || !readWhole(object, QStringLiteral("weight"), 0, kMostLoraWeightPercent, weight, error))
        return false;
    said.name = said.name.trimmed();
    said.triggerWords = said.triggerWords.trimmed();
    said.weight = static_cast<int>(weight);
    out = said;
    return true;
}

QStringList enhanceRoleFolders(const QString& role)
{
    if (role == QLatin1String("diffusion"))
        return {QLatin1String(EnhanceFolder::kDiffusionModels), QLatin1String(EnhanceFolder::kUnet)};
    if (role == QLatin1String("textEncoder"))
        return {QLatin1String(EnhanceFolder::kTextEncoders), QLatin1String(EnhanceFolder::kClip)};
    if (role == QLatin1String("vae"))
        return {QLatin1String(EnhanceFolder::kVae)};
    return {};
}

QString enhanceSizeText(qint64 bytes)
{
    return QLocale::system().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

QString enhanceDownloadPath(const QString& modelsFolder, const EnhanceModelFile& file)
{
    const QStringList folders = enhanceRoleFolders(file.role);
    const QDir root(modelsFolder);
    return folders.isEmpty() ? root.filePath(file.name) : QDir(root.filePath(folders.front())).filePath(file.name);
}

} // namespace pose
