// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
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
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace pose {

namespace {

constexpr const char* kProbeFormat = "posestudio.enhance-probes";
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

QString sizeText(qint64 bytes)
{
    return QString::number(bytes / (1024.0 * 1024.0 * 1024.0), 'f', 1) + QStringLiteral(" GB");
}

QJsonObject probeToJson(qint64 size, qint64 modified, const EnhanceProbeResult& r)
{
    QJsonObject o;
    o.insert(QStringLiteral("size"), double(size));
    o.insert(QStringLiteral("modified"), double(modified));
    o.insert(QStringLiteral("ok"), r.ok);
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
    folders.probeCache = QDir(data).filePath(QStringLiteral("ai-model-probes.json"));
    folders.probeStamp = QCoreApplication::applicationVersion();

    folders.user << folders.standard;
    for (const QString& folder : extra) {
        if (folder.trimmed().isEmpty())
            continue;
        const bool known = std::any_of(folders.user.cbegin(), folders.user.cend(), [&](const QString& f) {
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
        || root.value(QStringLiteral("stamp")).toString() != m_folders.probeStamp)
        return;  // another PoseStudio's results: read again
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
        const QString key = PathRules::cleanedPath(it.key());
        if (probe.size >= 0 && (!r.ok || !r.family.isEmpty()) && !m_probes.contains(key))
            m_probes.insert(key, probe);
    }
}

void EnhanceModelStore::walkUserFolders()
{
    m_userFiles.clear();
    for (const QString& folder : std::as_const(m_folders.user)) {
        const QString root = PathRules::cleanedPath(folder);
        if (!QFileInfo(root).isDir())
            continue;  // not made yet, or a drive that is not there: nothing to list
        QDirIterator it(root, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                        QDirIterator::Subdirectories);
        int visited = 0;
        while (it.hasNext()) {
            const QString path = PathRules::cleanedPath(it.next());
            if (++visited > kMostEntries) {
                m_problems << tr("%1 has too many files to look through; only part of it was.").arg(root);
                break;
            }
            const QFileInfo info = it.fileInfo();
            if (!info.isFile() || !isModelFile(info.fileName()))
                continue;
            if (HiddenNames::inHiddenPath(path, root))
                continue;
            const int depth = int(QDir(root).relativeFilePath(path).count(QLatin1Char('/')));
            if (depth > kMostDepth)
                continue;
            if (isStandardFile(path))
                continue;  // a standard model's own file: it is that model, never one of the user's
            const bool known = std::any_of(m_userFiles.cbegin(), m_userFiles.cend(), [&](const QString& f) {
                return PathRules::samePath(f, path);
            });
            if (!known)
                m_userFiles << path;
        }
    }
    std::sort(m_userFiles.begin(), m_userFiles.end(), [](const QString& a, const QString& b) {
        return QFileInfo(a).fileName().compare(QFileInfo(b).fileName(), Qt::CaseInsensitive) < 0;
    });
}

bool EnhanceModelStore::isStandardFile(const QString& path) const
{
    const QFileInfo info(path);
    if (!PathRules::samePath(info.absolutePath(), m_folders.standard))
        return false;
    for (const EnhanceManifest& m : m_manifests) {
        for (const EnhanceModelFile& f : m.files) {
            if (f.name.compare(info.fileName(), Qt::CaseInsensitive) == 0)
                return true;
        }
    }
    return false;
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
    return QDir(m_folders.standard).filePath(file.name);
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
    for (const QString& file : m_userFiles) {
        if (!probeResult(file, unused))
            out << file;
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
    for (const QString& file : m_userFiles) {
        const auto found = m_probes.constFind(PathRules::cleanedPath(file));
        if (found != m_probes.constEnd())
            files.insert(found.key(), probeToJson(found->size, found->modified, found->result));
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), QLatin1String(kProbeFormat));
    root.insert(QStringLiteral("version"), 1);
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
        choice.note = tr("Not downloaded yet (%1).").arg(sizeText(choice.missingBytes));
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
                            .arg(lender->name, sizeText(missing));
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
        const bool part = std::any_of(parts.cbegin(), parts.cend(), [&](const QString& p) {
            return PathRules::samePath(p, file);
        });
        if (part)
            continue;
        // (The helper's words name the file, which the list names already: "a LoRA, not a model".)
        QString reason = result.error;
        for (const QString& spelled : {file, QDir::toNativeSeparators(file)})
            reason.remove(spelled);
        while (reason.endsWith(QLatin1Char(':')) || reason.endsWith(QLatin1Char(' ')))
            reason.chop(1);
        out.push_back({file, reason.isEmpty() ? tr("not a model PoseStudio can run") : reason});
    }
    return out;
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
