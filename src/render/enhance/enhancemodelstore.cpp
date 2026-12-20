// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancemodelstore.cpp
 * @brief The AI Enhance models this machine has (see enhancemodelstore.h).
 */

#include "enhancemodelstore.h"

#include "hiddennames.h"
#include "pathrules.h"
#include "runmode.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <functional>

namespace pose {

namespace {

constexpr const char* kProbeFormat = "posestudio.enhance-probes";
/// The probe cache's version: 2 (2026-12-13) keeps the LoRAs and the layers' sizes — results kept
/// by version 1, which read a LoRA as no model and kept no sizes, are read again.
constexpr int kProbeVersion = 2;
constexpr const char* kFamiliesFile = "families.json";
// How deep the user's folders are walked, and how many entries one walk may visit: a folder
// listed by mistake (a whole drive) must not stall the Model picker.
constexpr int kMostDepth = 4;
constexpr int kMostEntries = 20000;

QString tr(const char* text)
{
    return QCoreApplication::translate("EnhanceModelStore", text);
}

bool isModelFile(const QString& name)
{
    return name.endsWith(QLatin1String(".gguf"), Qt::CaseInsensitive)
           || name.endsWith(QLatin1String(".safetensors"), Qt::CaseInsensitive);
}

/// The helper's reason for a file, less the file's own name (which a list names already).
QString reasonOf(const QString& file, const EnhanceProbeResult& result)
{
    QString reason = result.error;
    for (const QString& spelled : {file, QDir::toNativeSeparators(file)})
        reason.remove(spelled);
    while (reason.endsWith(QLatin1Char(':')) || reason.endsWith(QLatin1Char(' ')))
        reason.chop(1);
    return reason;
}

QJsonObject probeToJson(qint64 size, qint64 modified, const EnhanceProbeResult& r)
{
    QJsonObject o;
    o.insert(QStringLiteral("size"), double(size));
    o.insert(QStringLiteral("modified"), double(modified));
    o.insert(QStringLiteral("ok"), r.ok);
    if (r.lora)
        o.insert(QStringLiteral("lora"), true);
    if (!r.shapes.isEmpty()) {
        QJsonArray shapes;
        for (const QPair<qint64, qint64>& shape : r.shapes)
            shapes.append(QJsonArray{double(shape.first), double(shape.second)});
        o.insert(QStringLiteral("shapes"), shapes);
    }
    if (r.ok) {
        o.insert(QStringLiteral("family"), r.family);
        o.insert(QStringLiteral("complete"), r.complete);
        o.insert(QStringLiteral("diffusion"), r.diffusion);
        o.insert(QStringLiteral("textEncoder"), r.textEncoder);
        o.insert(QStringLiteral("vae"), r.vae);
    } else {
        o.insert(QStringLiteral("error"), r.error);
    }
    return o;
}

} // namespace

QString EnhanceModelStore::defaultModelsFolder()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
        .filePath(QLatin1String(kFolderName));
}

EnhanceModelStore::Folders EnhanceModelStore::defaultFolders(const QString& modelsFolder, const QStringList& extra)
{
    Folders folders;
    // (POSESTUDIO_ENHANCE_MANIFESTS names another folder of descriptions: a test's stand-in models.)
    const QString manifestLever = qEnvironmentVariable("POSESTUDIO_ENHANCE_MANIFESTS");
    folders.manifests = !manifestLever.isEmpty()
        ? manifestLever
        : QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("engines/enhance/models"));
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const QString lever = qEnvironmentVariable("POSESTUDIO_ENHANCE_MODELS_DIR");
    folders.standard = PathRules::cleanedPath(!lever.isEmpty()                    ? lever
                                              : !modelsFolder.trimmed().isEmpty() ? modelsFolder
                                                                                  : defaultModelsFolder());
    const QDir root(folders.standard);
    folders.loras = PathRules::cleanedPath(root.filePath(QLatin1String(kLorasFolderName)));
    folders.probeCache = QDir(data).filePath(QStringLiteral("ai-model-probes.json"));
    folders.probeStamp = QCoreApplication::applicationVersion();

    // The user's models: ComfyUI's model folders (enhancemodels.h's layout), `unet` its earlier
    // name for diffusion_models.
    for (const char* name : {EnhanceFolder::kCheckpoints, EnhanceFolder::kDiffusionModels, EnhanceFolder::kUnet})
        folders.user << PathRules::cleanedPath(root.filePath(QLatin1String(name)));
    for (const QString& folder : extra) {
        if (folder.trimmed().isEmpty())
            continue;
        // (The models folder itself is read by its folders: walked whole, its text_encoders and vae
        // and its top would be read as models of the user's.)
        const bool known = PathRules::samePath(folder, folders.standard)
                           || std::any_of(folders.user.cbegin(), folders.user.cend(), [&](const QString& f) {
                                  return PathRules::samePath(f, folder);
                              });
        if (!known)
            folders.user << PathRules::cleanedPath(folder);
    }
    return folders;
}

EnhanceModelStore::EnhanceModelStore(Folders folders) : m_folders(std::move(folders)) {}

void EnhanceModelStore::refresh()
{
    m_problems.clear();
    readDescriptions();
    readProbeCache();
    walkUserFolders();
    findStandardFiles();
}

void EnhanceModelStore::findStandardFiles()
{
    m_standardFiles.clear();
    for (const EnhanceManifest& m : m_manifests) {
        const EnhanceModelFile* diffusion = m.file(QStringLiteral("diffusion"));
        if (diffusion == nullptr)
            continue;
        const QString path = PathRules::cleanedPath(standardFilePath(*diffusion));
        const QFileInfo info(path);
        // (Downloaded: there at its size. A file still arriving is read once it has.)
        if (info.isFile() && info.size() == diffusion->bytes && !m_standardFiles.contains(path))
            m_standardFiles << path;
    }
}

void EnhanceModelStore::readDescriptions()
{
    m_manifests.clear();
    m_families = EnhanceFamilies();
    const QDir dir(m_folders.manifests);
    if (m_folders.manifests.isEmpty() || !dir.exists()) {
        m_problems << tr("No AI Enhance model descriptions at %1.").arg(m_folders.manifests);
        return;
    }
    const QStringList names = dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (const QString& name : names) {
        QFile file(dir.filePath(name));
        if (!file.open(QIODevice::ReadOnly)) {
            m_problems << tr("%1 could not be read.").arg(file.fileName());
            continue;
        }
        const QByteArray json = file.readAll();
        QString error;
        if (name.compare(QLatin1String(kFamiliesFile), Qt::CaseInsensitive) == 0) {
            if (!readEnhanceFamilies(json, m_families, &error))
                m_problems << QStringLiteral("%1: %2").arg(file.fileName(), error);
            continue;
        }
        EnhanceManifest manifest;
        if (!readEnhanceManifest(json, manifest, &error)) {
            m_problems << QStringLiteral("%1: %2").arg(file.fileName(), error);
            continue;
        }
        if (this->manifest(manifest.id) != nullptr) {
            m_problems << tr("%1: a second model with the id \"%2\"").arg(file.fileName(), manifest.id);
            continue;
        }
        // Two manifests may share a file (another quantization of a model with the same text
        // encoder); under one name it must be one file.
        bool clash = false;
        for (const EnhanceManifest& other : std::as_const(m_manifests)) {
            for (const EnhanceModelFile& a : other.files) {
                for (const EnhanceModelFile& b : manifest.files) {
                    if (a.name.compare(b.name, Qt::CaseInsensitive) == 0 && a.sha256 != b.sha256) {
                        m_problems << tr("%1: \"%2\" is another file in %3").arg(file.fileName(), b.name, other.id);
                        clash = true;
                    }
                }
            }
        }
        if (!clash)
            m_manifests.push_back(manifest);
    }
}

void EnhanceModelStore::readProbeCache()
{
    // Results recorded since (and not saved yet) are kept: a file's entry is only taken where
    // there is none, and a stale one of either kind is told by its size and date.
    if (m_folders.probeCache.isEmpty())
        return;
    QFile file(m_folders.probeCache);
    if (!file.open(QIODevice::ReadOnly))
        return;  // none yet
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (root.value(QStringLiteral("format")).toString() != QLatin1String(kProbeFormat)
        || root.value(QStringLiteral("stamp")).toString() != m_folders.probeStamp
        || root.value(QStringLiteral("version")).toInt() != kProbeVersion)
        return;  // another PoseStudio's results, or kept another way: read again
    const QJsonObject files = root.value(QStringLiteral("files")).toObject();
    for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
        const QJsonObject o = it.value().toObject();
        Probe probe;
        probe.size = qint64(o.value(QStringLiteral("size")).toDouble(-1));
        probe.modified = qint64(o.value(QStringLiteral("modified")).toDouble());
        EnhanceProbeResult& r = probe.result;
        r.ok = o.value(QStringLiteral("ok")).toBool();
        r.family = o.value(QStringLiteral("family")).toString();
        r.complete = o.value(QStringLiteral("complete")).toBool();
        r.diffusion = o.value(QStringLiteral("diffusion")).toBool();
        r.textEncoder = o.value(QStringLiteral("textEncoder")).toBool();
        r.vae = o.value(QStringLiteral("vae")).toBool();
        r.error = o.value(QStringLiteral("error")).toString();
        r.lora = o.value(QStringLiteral("lora")).toBool();
        for (const QJsonValue& shape : o.value(QStringLiteral("shapes")).toArray()) {
            const QJsonArray pair = shape.toArray();
            if (pair.size() == 2 && pair.at(0).toDouble() > 0 && pair.at(1).toDouble() > 0)
                r.shapes.push_back({qint64(pair.at(0).toDouble()), qint64(pair.at(1).toDouble())});
        }
        const QString key = PathRules::cleanedPath(it.key());
        if (probe.size >= 0 && (!r.ok || !r.family.isEmpty()) && !m_probes.contains(key))
            m_probes.insert(key, probe);
    }
}

void EnhanceModelStore::walkUserFolders()
{
    m_userFiles.clear();
    m_loraFiles.clear();
    m_strayFiles.clear();
    // Model files at the models folder's top, the user's place for them before the layout: in no
    // folder that is read, and said (strayFiles()). A standard model's file there is that file.
    if (!m_folders.standard.isEmpty()) {
        // (A FILE that is a symbolic link is a file: model managers that keep one store and link
        // it into each program's folder make every model one.)
        const QFileInfoList top = QDir(m_folders.standard).entryInfoList(QDir::Files, QDir::Name);
        for (const QFileInfo& info : top) {
            if (HiddenNames::isHidden(info.fileName()) || !isModelFile(info.fileName()))
                continue;
            const QString path = PathRules::cleanedPath(info.filePath());
            if (!isStandardFile(path))
                m_strayFiles << path;
        }
    }
    // (A folder named among the user's that holds the loras folder — a check tool's, which walks
    // the whole models folder — does not go into it.)
    for (const QString& folder : std::as_const(m_folders.user))
        walkFolder(folder, m_folders.loras, true, m_userFiles);
    if (!m_folders.loras.isEmpty())
        walkFolder(m_folders.loras, QString(), false, m_loraFiles);
    for (QStringList* files : {&m_userFiles, &m_loraFiles}) {
        std::sort(files->begin(), files->end(), [](const QString& a, const QString& b) {
            return QFileInfo(a).fileName().compare(QFileInfo(b).fileName(), Qt::CaseInsensitive) < 0;
        });
    }
}

void EnhanceModelStore::walkFolder(const QString& folder, const QString& skip, bool standardTop, QStringList& out)
{
    const QString root = PathRules::cleanedPath(folder);
    if (!QFileInfo(root).isDir())
        return;  // not made yet, or a drive that is not there: nothing to list
    // A folder is listed, and only the folders that can hold a model are gone into: none with
    // a dot name, none deeper than kMostDepth. (One iterator over the whole tree, as it was,
    // walked everything first and left out afterwards: a models folder with another tool's
    // whole installation in it — a Python environment under a dot folder, six levels of
    // packages — spent its kMostEntries there and never reached the models.)
    int  visited = 0;
    bool cut = false;
    const std::function<void(const QString&, int)> walk = [&](const QString& folderPath, int depth) {
        // (Files that are symbolic links are listed like any file — a shared model store linked
        // in — while a linked FOLDER below is not gone into: a link may lead back up the tree.)
        const QFileInfoList entries = QDir(folderPath).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QFileInfo& info : entries) {
            if (cut)
                return;
            if (++visited > kMostEntries) {
                m_problems << tr("%1 has too many files to look through; only part of it was.").arg(root);
                cut = true;
                return;
            }
            if (HiddenNames::isHidden(info.fileName()))
                continue;
            if (info.isDir()) {
                if (info.isSymLink() || info.isJunction())
                    continue;
                if (depth < kMostDepth && (skip.isEmpty() || !PathRules::samePath(info.filePath(), skip)))
                    walk(info.filePath(), depth + 1);
                continue;
            }
            if (!info.isFile() || !isModelFile(info.fileName()))
                continue;
            const QString path = PathRules::cleanedPath(info.filePath());
            if (standardTop && isStandardFile(path))
                continue;  // a standard model's own file: it is that model, never one of the user's
            const bool known = std::any_of(out.cbegin(), out.cend(), [&](const QString& f) {
                return PathRules::samePath(f, path);
            });
            if (!known)
                out << path;
        }
    };
    walk(root, 0);
}

bool EnhanceModelStore::isStandardFile(const QString& path) const
{
    const QFileInfo info(path);
    for (const EnhanceManifest& m : m_manifests) {
        for (const EnhanceModelFile& f : m.files) {
            if (f.name.compare(info.fileName(), Qt::CaseInsensitive) != 0)
                continue;
            for (const QString& place : standardFileCandidates(f)) {
                if (PathRules::samePath(QFileInfo(place).absolutePath(), info.absolutePath()))
                    return true;
            }
        }
    }
    return false;
}

QStringList EnhanceModelStore::standardFileCandidates(const EnhanceModelFile& file) const
{
    const QDir root(m_folders.standard);
    QStringList out;
    for (const QString& folder : enhanceRoleFolders(file.role))
        out << QDir(root.filePath(folder)).filePath(file.name);
    out << root.filePath(file.name);  // (downloaded there before the layout)
    return out;
}

int EnhanceModelStore::moveStandardFilesIntoPlace(QStringList* moved, QStringList* failed) const
{
    if (RunMode::isolated() || m_folders.standard.isEmpty())
        return 0;
    int count = 0;
    for (const EnhanceManifest& m : m_manifests) {
        for (const EnhanceModelFile& f : m.files) {
            const QString top = QDir(m_folders.standard).filePath(f.name);
            const QString place = enhanceDownloadPath(m_folders.standard, f);
            if (PathRules::samePath(top, place))
                continue;
            const QFileInfo found(top);
            // (Only a file at its size, the download's: a file still arriving, or another file of
            // that name, is left where it is. And never over a file already in place.)
            if (!found.isFile() || found.size() != f.bytes || QFileInfo::exists(place))
                continue;
            if (!QDir().mkpath(QFileInfo(place).path()) || !QFile::rename(top, place)) {
                if (failed != nullptr)
                    *failed << tr("%1 could not be moved into %2.")
                                   .arg(QDir::toNativeSeparators(top), QDir::toNativeSeparators(QFileInfo(place).path()));
                continue;
            }
            ++count;
            if (moved != nullptr)
                *moved << PathRules::cleanedPath(place);
        }
    }
    return count;
}

const EnhanceManifest* EnhanceModelStore::manifest(const QString& id) const
{
    for (const EnhanceManifest& m : m_manifests) {
        if (m.id == id)
            return &m;
    }
    return nullptr;
}

QString EnhanceModelStore::standardFilePath(const EnhanceModelFile& file) const
{
    const QStringList places = standardFileCandidates(file);
    for (const QString& place : places) {
        const QFileInfo info(place);
        if (info.isFile() && info.size() == file.bytes)
            return place;
    }
    // None whole: where one is arriving (a file of the name that is not whole yet), else where it
    // will be downloaded to.
    for (const QString& place : places) {
        if (QFileInfo(place).isFile())
            return place;
    }
    return enhanceDownloadPath(m_folders.standard, file);
}

qint64 EnhanceModelStore::missingBytes(const EnhanceManifest& manifest) const
{
    qint64 missing = 0;
    for (const EnhanceModelFile& f : manifest.files) {
        const QFileInfo info(standardFilePath(f));
        if (!info.isFile() || info.size() != f.bytes)
            missing += f.bytes;
    }
    return missing;
}

QStringList EnhanceModelStore::unprobedFiles() const
{
    QStringList out;
    EnhanceProbeResult unused;
    for (const QStringList* files : {&m_userFiles, &m_loraFiles, &m_standardFiles}) {
        for (const QString& file : *files) {
            if (!probeResult(file, unused) && !out.contains(file))
                out << file;
        }
    }
    return out;
}

bool EnhanceModelStore::probeResult(const QString& file, EnhanceProbeResult& out) const
{
    const auto found = m_probes.constFind(PathRules::cleanedPath(file));
    if (found == m_probes.constEnd())
        return false;
    const QFileInfo info(file);
    if (!info.isFile() || info.size() != found->size
        || info.lastModified().toMSecsSinceEpoch() != found->modified)
        return false;
    out = found->result;
    return true;
}

void EnhanceModelStore::setProbeResult(const QString& file, const EnhanceProbeResult& result)
{
    const QFileInfo info(file);
    Probe probe;
    probe.size = info.size();
    probe.modified = info.lastModified().toMSecsSinceEpoch();
    probe.result = result;
    m_probes.insert(PathRules::cleanedPath(file), probe);
}

bool EnhanceModelStore::saveProbeCache(QString* error) const
{
    if (m_folders.probeCache.isEmpty() || RunMode::isolated())
        return true;
    QJsonObject files;
    for (const QStringList* list : {&m_userFiles, &m_loraFiles, &m_standardFiles}) {
        for (const QString& file : *list) {
            const auto found = m_probes.constFind(PathRules::cleanedPath(file));
            // (A reading that never ended — the helper died or was too slow, for whatever reason —
            // is this run's word, not the file's: the next run reads the file again.)
            if (found != m_probes.constEnd() && !found->result.unfinished)
                files.insert(found.key(), probeToJson(found->size, found->modified, found->result));
        }
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), QLatin1String(kProbeFormat));
    root.insert(QStringLiteral("version"), kProbeVersion);
    root.insert(QStringLiteral("stamp"), m_folders.probeStamp);
    root.insert(QStringLiteral("files"), files);

    QDir().mkpath(QFileInfo(m_folders.probeCache).absolutePath());
    QSaveFile out(m_folders.probeCache);
    if (!out.open(QIODevice::WriteOnly) || out.write(QJsonDocument(root).toJson()) < 0 || !out.commit()) {
        if (error != nullptr)
            *error = tr("%1 could not be written: %2").arg(m_folders.probeCache, out.errorString());
        return false;
    }
    return true;
}

EnhanceModelChoice EnhanceModelStore::standardChoice(const EnhanceManifest& manifest) const
{
    EnhanceModelChoice choice;
    choice.key = QStringLiteral("standard:") + manifest.id;
    choice.name = manifest.name;
    choice.family = manifest.family;
    choice.standard = true;
    choice.manifestId = manifest.id;
    choice.recipe = manifest.defaults;
    choice.missingBytes = missingBytes(manifest);
    choice.ready = choice.missingBytes == 0;
    if (!choice.ready)
        choice.note = tr("Not downloaded yet (%1).").arg(enhanceSizeText(choice.missingBytes));
    choice.model.flashAttention = manifest.defaults.flashAttention;
    for (const EnhanceModelFile& f : manifest.files) {
        const QString path = standardFilePath(f);
        if (f.role == QLatin1String("diffusion"))
            choice.model.diffusion = path;
        else if (f.role == QLatin1String("textEncoder"))
            choice.model.textEncoder = path;
        else if (f.role == QLatin1String("vae"))
            choice.model.vae = path;
    }
    return choice;
}

bool EnhanceModelStore::userChoice(const QString& file, const EnhanceProbeResult& result,
                                   EnhanceModelChoice& choice) const
{
    if (!result.ok)
        return false;
    const QFileInfo info(file);
    choice.key = PathRules::cleanedPath(file);
    choice.name = info.completeBaseName();
    choice.family = result.family;
    // Its family's settings; for a family the settings file does not name, those of the standard
    // model of that family (a user's own quantization of it runs as the standard one does).
    const auto named = m_families.byFamily.constFind(result.family);
    if (named != m_families.byFamily.constEnd()) {
        choice.recipe = named.value();
    } else {
        choice.recipe = m_families.fallback;
        for (const EnhanceManifest& m : m_manifests) {
            if (m.family == result.family) {
                choice.recipe = m.defaults;
                break;
            }
        }
    }
    choice.model.diffusion = info.absoluteFilePath();

    // Its override, if it has one.
    EnhanceOverride said;
    const QString overridePath = info.dir().filePath(info.completeBaseName() + QStringLiteral(".json"));
    if (QFileInfo(overridePath).isFile()) {
        QFile overrideFile(overridePath);
        QString error;
        if (!overrideFile.open(QIODevice::ReadOnly)) {
            error = overrideFile.errorString();
        } else if (!applyEnhanceOverride(overrideFile.readAll(), choice.recipe, &said, &error)) {
            // (error set)
        }
        if (!error.isEmpty()) {
            choice.note = tr("Its settings file %1 could not be read: %2").arg(overridePath, error);
            return true;  // listed, and not ready: run with settings it was not given, it would not be
        }
        if (!said.name.isEmpty())
            choice.name = said.name;
    }
    choice.model.flashAttention = choice.recipe.flashAttention;

    if (result.complete) {
        choice.ready = true;
        return true;
    }

    // The parts it does not carry: the ones its override names, else its family's standard model's.
    bool missingPart = false;
    auto ownPart = [&](const QString& given, QString& out, bool carried) {
        if (carried || given.isEmpty())
            return;
        // (A settings file is read as data, and may have come with a model from anywhere: a part
        // it names on ANOTHER COMPUTER — a share, a path that begins with two slashes — is not
        // looked for. Asking whether such a file is there is a connection to that computer, made
        // with the user's account, each time the model list is read. The models folder itself may
        // be on a share: the user chose it.)
        const QString written = QDir::fromNativeSeparators(given.trimmed());
        if (written.startsWith(QLatin1String("//"))) {
            choice.note = tr("The file %1 its settings name is on another computer, which is not read.").arg(given);
            missingPart = true;
            return;
        }
        const QString path = info.dir().filePath(given);
        if (QFileInfo(path).isFile()) {
            out = QFileInfo(path).absoluteFilePath();
        } else {
            choice.note = tr("The file %1 its settings name is not there.").arg(path);
            missingPart = true;
        }
    };
    ownPart(said.textEncoder, choice.model.textEncoder, result.textEncoder);
    ownPart(said.vae, choice.model.vae, result.vae);
    if (missingPart)
        return true;
    const bool needsTextEncoder = !result.textEncoder && choice.model.textEncoder.isEmpty();
    const bool needsVae = !result.vae && choice.model.vae.isEmpty();
    if (!needsTextEncoder && !needsVae) {
        choice.ready = true;
        return true;
    }

    const EnhanceManifest* lender = nullptr;
    for (const EnhanceManifest& m : m_manifests) {
        if (m.family == result.family && (!needsTextEncoder || m.file(QStringLiteral("textEncoder")) != nullptr)
            && (!needsVae || m.file(QStringLiteral("vae")) != nullptr)) {
            lender = &m;
            break;
        }
    }
    if (lender == nullptr) {
        choice.note = tr("It carries no text encoder or VAE, and PoseStudio has none for its family "
                         "(%1). Name them in %2.")
                          .arg(result.family, QDir::toNativeSeparators(overridePath));
        return true;
    }
    choice.manifestId = lender->id;
    qint64 missing = 0;
    auto borrow = [&](const QString& role, QString& out) {
        const EnhanceModelFile* f = lender->file(role);
        out = standardFilePath(*f);
        const QFileInfo part(out);
        if (!part.isFile() || part.size() != f->bytes)
            missing += f->bytes;
    };
    if (needsTextEncoder)
        borrow(QStringLiteral("textEncoder"), choice.model.textEncoder);
    if (needsVae)
        borrow(QStringLiteral("vae"), choice.model.vae);
    choice.missingBytes = missing;
    choice.ready = missing == 0;
    choice.note = choice.ready
                      ? tr("Runs with the text encoder and VAE of %1.").arg(lender->name)
                      : tr("Needs the text encoder and VAE of %1, not downloaded yet (%2).")
                            .arg(lender->name, enhanceSizeText(missing));
    return true;
}

QVector<EnhanceRefusedFile> EnhanceModelStore::refusedFiles() const
{
    // The parts an override names (a model's own text encoder and VAE) are no refusals.
    QStringList parts;
    for (const QString& file : m_userFiles) {
        const QFileInfo info(file);
        const QString overridePath = info.dir().filePath(info.completeBaseName() + QStringLiteral(".json"));
        QFile overrideFile(overridePath);
        if (!overrideFile.open(QIODevice::ReadOnly))
            continue;
        EnhanceRecipe unused;
        EnhanceOverride said;
        if (!applyEnhanceOverride(overrideFile.readAll(), unused, &said, nullptr))
            continue;
        for (const QString& part : {said.textEncoder, said.vae}) {
            if (!part.isEmpty())
                parts << PathRules::cleanedPath(info.dir().filePath(part));
        }
    }
    QVector<EnhanceRefusedFile> out;
    for (const QString& file : m_userFiles) {
        EnhanceProbeResult result;
        if (!probeResult(file, result) || result.ok)
            continue;
        if (result.lora) {
            // (A LoRA among the models: the LoRA pickers list the loras folder alone.)
            out.push_back({file, tr("a LoRA: put it in the loras folder")});
            continue;
        }
        const bool part = std::any_of(parts.cbegin(), parts.cend(), [&](const QString& p) {
            return PathRules::samePath(p, file);
        });
        if (part)
            continue;
        const QString reason = reasonOf(file, result);
        out.push_back({file, reason.isEmpty() ? tr("not a model PoseStudio can run") : reason});
    }
    return out;
}

QVector<EnhanceRefusedFile> EnhanceModelStore::refusedLoraFiles() const
{
    QVector<EnhanceRefusedFile> out;
    for (const QString& file : m_loraFiles) {
        EnhanceProbeResult result;
        if (!probeResult(file, result) || result.lora)
            continue;
        if (result.ok) {
            out.push_back({file, tr("a model, not a LoRA: put it in the checkpoints or diffusion_models folder")});
            continue;
        }
        const QString reason = reasonOf(file, result);
        out.push_back({file, reason.isEmpty() ? tr("not a LoRA") : reason});
    }
    return out;
}

QVector<EnhanceLoraChoice> EnhanceModelStore::loras() const
{
    QVector<EnhanceLoraChoice> out;
    for (const QString& file : m_loraFiles) {
        EnhanceProbeResult result;
        if (!probeResult(file, result) || !result.lora)
            continue;
        const QFileInfo info(file);
        EnhanceLoraChoice lora;
        lora.key = PathRules::cleanedPath(file);
        lora.name = info.completeBaseName();
        lora.shapes = result.shapes;
        const QString settingsPath = info.dir().filePath(info.completeBaseName() + QStringLiteral(".json"));
        if (QFileInfo(settingsPath).isFile()) {
            QFile settingsFile(settingsPath);
            EnhanceLoraSettings said;
            QString error;
            if (!settingsFile.open(QIODevice::ReadOnly))
                error = settingsFile.errorString();
            else if (!readEnhanceLoraSettings(settingsFile.readAll(), said, &error)) {
                // (error set)
            }
            if (error.isEmpty()) {
                if (!said.name.isEmpty())
                    lora.name = said.name;
                lora.triggerWords = said.triggerWords;
                lora.weight = said.weight;
            } else {
                // (Listed all the same, at the usual weight: the file is the LoRA, its settings an aid.)
                lora.note = tr("Its settings file %1 could not be read: %2").arg(QDir::toNativeSeparators(settingsPath), error);
            }
        }
        out.push_back(lora);
    }
    return out;
}

EnhanceLoraFit EnhanceModelStore::loraFit(const EnhanceLoraChoice& lora, const EnhanceModelChoice& model) const
{
    EnhanceLoraFit fit;
    if (lora.shapes.isEmpty()) {
        fit.note = tr("Which model it is for cannot be read from its file.");
        return fit;
    }
    EnhanceProbeResult modelResult;
    if (model.model.diffusion.isEmpty() || !probeResult(model.model.diffusion, modelResult)) {
        fit.note = tr("%1 has not been read yet: whether the LoRA fits it is not known.").arg(model.name);
        return fit;
    }
    if (modelResult.shapes.isEmpty()) {
        fit.note = tr("The sizes of %1's layers cannot be read from its file: whether the LoRA fits it is not known.")
                       .arg(model.name);
        return fit;
    }
    // (Both lists are sorted: a walk of the two.)
    int matched = 0;
    auto at = modelResult.shapes.cbegin();
    for (const QPair<qint64, qint64>& shape : lora.shapes) {
        at = std::lower_bound(at, modelResult.shapes.cend(), shape);
        if (at != modelResult.shapes.cend() && *at == shape)
            ++matched;
    }
    const int count = static_cast<int>(lora.shapes.size());
    if (matched >= kLoraFitShare * count) {
        fit.verdict = EnhanceLoraFit::Verdict::Fits;
        return fit;
    }
    fit.verdict = EnhanceLoraFit::Verdict::DoesNotFit;
    fit.note = matched == 0
                   ? tr("Made for another model: none of the layers it changes are in %1.").arg(model.name)
                   : tr("Made for another model: %1 of the %2 kinds of layer it changes are not in %3.")
                         .arg(count - matched)
                         .arg(count)
                         .arg(model.name);
    return fit;
}

QVector<EnhanceModelChoice> EnhanceModelStore::choices() const
{
    QVector<EnhanceModelChoice> out;
    for (const EnhanceManifest& m : m_manifests)
        out.push_back(standardChoice(m));
    for (const QString& file : m_userFiles) {
        EnhanceProbeResult result;
        EnhanceModelChoice choice;
        if (probeResult(file, result) && userChoice(file, result, choice))
            out.push_back(choice);
    }
    return out;
}

} // namespace pose
