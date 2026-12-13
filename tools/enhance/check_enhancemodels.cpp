// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_enhancemodels.cpp
 * @brief PoseStudioEnhanceModelCheck (CTest enhance-model-check): the AI Enhance models — the
 *        descriptions, the store, the prober and the downloader.
 *
 *  - THE DESCRIPTIONS: the manifest, families and override readers on sound and damaged JSON,
 *    and every description shipped in engines/enhance/models read as the application reads it.
 *  - THE STORE AND THE PROBER: a store over folders made here — descriptions, a standard folder,
 *    a user folder of model files written by tools/enhance/testmodelfiles.h — read by the test
 *    helper (PoseStudioEnhanceFake): which files are models, which can run, what a diffusion-only
 *    file borrows, the override beside a file, the probe cache, a helper that crashes or hangs on
 *    one file, a missing and a mute helper.
 *  - THE DOWNLOADER, against a small HTTP server in this process (no network): a fresh download,
 *    files already there, a connection cut and continued (by a retry, and by a second start), a
 *    server that ignores ranges, a redirect, a checksum that differs, a size that differs, a 404,
 *    a server that goes quiet, a refused connection, a cancel and its continuation, a whole
 *    partial file checked without a request, and the refusal in a scripted run.
 */

#include "checktool.h"
#include "checktool_qt.h"

#include "enhancedownloader.h"
#include "enhancemodels.h"
#include "enhancemodelstore.h"
#include "enhanceprober.h"
#include "pathrules.h"
#include "testmodelfiles.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QPointer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include <cstdio>
#include <functional>
#include <memory>
#include <string>

#ifndef POSESTUDIO_ENHANCE_FAKE_PATH
#error "POSESTUDIO_ENHANCE_FAKE_PATH names the test helper (cmake/Tools.cmake)"
#endif
#ifndef POSESTUDIO_ENHANCE_MODELS_SOURCE
#error "POSESTUDIO_ENHANCE_MODELS_SOURCE names engines/enhance/models (cmake/Tools.cmake)"
#endif

namespace {

using checktool::check;
using checktool::note;
using checktool::section;
using pose::EnhanceDownloader;
using pose::EnhanceManifest;
using pose::EnhanceModelChoice;
using pose::EnhanceModelFile;
using pose::EnhanceModelStore;
using pose::EnhanceProbeResult;
using pose::EnhanceProber;
using pose::EnhanceRefusedFile;
using pose::EnhanceRecipe;

const char* const kUsage =
    "PoseStudioEnhanceModelCheck: the AI Enhance model descriptions, the model store, the prober (against\n"
    "the test helper, PoseStudioEnhanceFake) and the downloader (against an HTTP server of its own).\n"
    "\n"
    "  PoseStudioEnhanceModelCheck    the checks\n"
    "  PoseStudioEnhanceModelCheck --download <manifest.json> <folder> [<stop after MB>]\n"
    "                                 downloads the manifest's files into the folder with the application's\n"
    "                                 downloader, printing its progress; with a number, the download is\n"
    "                                 stopped after that many megabytes and started again (a resume against\n"
    "                                 the real host)\n"
    "  PoseStudioEnhanceModelCheck --list <helper> <models folder> [<more folders>...]\n"
    "                                 the store over those folders with the shipped descriptions: each model\n"
    "                                 file read by the helper (timed), then the Model picker's choices.\n"
    "                                 Writes nothing.\n";

// Levers a developer's shell may carry that would change what the checks see.
const char* const kLevers[] = {
    "POSESTUDIO_ENHANCE_HELPER",        "POSESTUDIO_ENHANCE_MODELS_DIR",
    "POSESTUDIO_ENHANCE_FAKE_STEP_MS",  "POSESTUDIO_ENHANCE_FAKE_CRASH_AT",
    "POSESTUDIO_ENHANCE_FAKE_PROTOCOL", "POSESTUDIO_ENHANCE_FAKE_MUTE",
    "POSESTUDIO_ENHANCE_FAKE_PROBE_CRASH", "POSESTUDIO_ENHANCE_FAKE_PROBE_HANG",
    "POSESTUDIO_IK_SCRIPT",             "POSESTUDIO_IK_SCRIPT_PREFS",
    "POSESTUDIO_IK_BENCH",              "POSESTUDIO_DUMP_SKELETON",
    "POSESTUDIO_MANUAL_SHOT",           "POSESTUDIO_LICENSE_SHOT",
    "POSESTUDIO_WHATS_NEW_SHOT",
};

QString fakePath()
{
    return QStringLiteral(POSESTUDIO_ENHANCE_FAKE_PATH);
}

/// Runs the event loop until @p done says so, or @p ms have passed. Whether it said so.
bool waitFor(const std::function<bool()>& done, int ms)
{
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        if (timer.elapsed() > ms)
            return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(1);
    }
    return true;
}

/// Runs the event loop for @p ms.
void settle(int ms)
{
    waitFor([] { return false; }, ms);
}

QByteArray randomBytes(int size, quint32 seed)
{
    QRandomGenerator random(seed);
    QByteArray bytes(size, Qt::Uninitialized);
    for (int i = 0; i < size; ++i)
        bytes[i] = char(random.bounded(256));
    return bytes;
}

QString sha256(const QByteArray& bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

bool writeBytes(const QString& path, const QByteArray& bytes)
{
    return checktool::writeFile(path, bytes);
}

// ---- the descriptions -------------------------------------------------------------------------------

const char* const kSoundManifest = R"({
  "format": "posestudio.enhance-model", "version": 1, "id": "test-model", "name": "Test Model",
  "family": "fake", "about": "A model for the checks.",
  "files": [
    {"role": "diffusion", "name": "test-model.gguf", "url": "https://example.com/m.gguf",
     "sha256": "ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef0123456789", "bytes": 1000,
     "license": "Apache-2.0", "source": "https://example.com"},
    {"role": "vae", "name": "test-vae.safetensors", "url": "http://127.0.0.1/v",
     "sha256": "0000000000000000000000000000000000000000000000000000000000000000", "bytes": 200,
     "license": "Apache-2.0"}
  ],
  "defaults": {"recipe": "img2img", "steps": 12, "cfg": 4.5, "sampler": "dpm++2m", "prompt": "p",
               "negative": "n", "denoise": [0.2, 0.6], "strength": 25, "maxPixels": 262144,
               "flashAttention": false, "aKeyOfANewerVersion": 7},
  "anotherNewKey": true
})";

/// The sound manifest with @p from replaced by @p to: one fault at a time.
QByteArray damaged(const char* from, const char* to)
{
    QByteArray json(kSoundManifest);
    const int at = json.indexOf(from);
    if (at < 0) {
        check(false, QStringLiteral("the check's own damage finds its place: ") + QString::fromLatin1(from));
        return json;
    }
    json.replace(at, int(qstrlen(from)), to);
    return json;
}

void checkRefused(const QByteArray& json, const char* what, const char* expected)
{
    EnhanceManifest manifest;
    QString error;
    const bool read = pose::readEnhanceManifest(json, manifest, &error);
    check(!read && error.contains(QLatin1String(expected), Qt::CaseInsensitive),
          QStringLiteral("a manifest with %1 is refused, saying so").arg(QLatin1String(what)), error);
}

void checkDescriptions()
{
    section("the descriptions");
    EnhanceManifest manifest;
    QString error;
    const bool read = pose::readEnhanceManifest(kSoundManifest, manifest, &error);
    check(read, "a sound manifest is read (keys of a newer version passed over)", error);
    check(manifest.id == QLatin1String("test-model") && manifest.name == QLatin1String("Test Model")
              && manifest.family == QLatin1String("fake") && manifest.files.size() == 2,
          "its id, name, family and files");
    const EnhanceModelFile* diffusion = manifest.file(QStringLiteral("diffusion"));
    check(diffusion != nullptr && diffusion->sha256.startsWith(QLatin1String("abcdef0123"))
              && diffusion->bytes == 1000,
          "a file's checksum is read in lower case, with its size");
    check(manifest.file(QStringLiteral("textEncoder")) == nullptr && manifest.totalBytes() == 1200,
          "a role it does not have is none; its bytes add up");
    const EnhanceRecipe& r = manifest.defaults;
    check(r.recipe == QLatin1String("img2img") && r.steps == 12 && r.cfg == 4.5
              && r.sampler == QLatin1String("dpm++2m") && r.prompt == QLatin1String("p")
              && r.negative == QLatin1String("n") && r.strength == 25 && r.maxPixels == 262144
              && !r.flashAttention,
          "its recipe");
    check(qAbs(r.denoiseFor(0) - 0.2) < 1e-12 && qAbs(r.denoiseFor(50) - 0.4) < 1e-12
              && qAbs(r.denoiseFor(100) - 0.6) < 1e-12 && qAbs(r.denoiseFor(-5) - 0.2) < 1e-12
              && qAbs(r.denoiseFor(250) - 0.6) < 1e-12,
          "Strength maps onto the denoise range, held to 0-100");

    checkRefused("{", "no JSON", "not JSON");
    checkRefused("[1]", "an array for an object", "object");
    checkRefused(damaged("posestudio.enhance-model", "posestudio.project"), "another format", "format");
    checkRefused(damaged("\"version\": 1", "\"version\": 2"), "a higher version", "newer");
    checkRefused(damaged("\"version\": 1", "\"version\": \"1\""), "a version that is text", "version");
    checkRefused(damaged("\"id\": \"test-model\"", "\"id\": \"Test Model\""), "an id with capitals and a space", "id");
    checkRefused(damaged("\"name\": \"Test Model\",", ""), "no name", "name");
    checkRefused(damaged("\"role\": \"vae\"", "\"role\": \"lora\""), "an unknown role", "role");
    checkRefused(damaged("\"role\": \"vae\"", "\"role\": \"diffusion\""), "two diffusion files", "two files");
    checkRefused(damaged("\"role\": \"diffusion\"", "\"role\": \"textEncoder\""), "no diffusion file", "diffusion");
    checkRefused(damaged("\"name\": \"test-vae.safetensors\"", "\"name\": \"../test-vae.safetensors\""),
                 "a file name with a folder in it", "plain file name");
    checkRefused(damaged("\"name\": \"test-vae.safetensors\"", "\"name\": \"TEST-model.gguf\""),
                 "two files of one name", "two files");
    checkRefused(damaged("https://example.com/m.gguf", "ftp://example.com/m.gguf"), "an ftp address", "http");
    checkRefused(damaged("0000000000000000000000000000000000000000000000000000000000000000",
                         "000000000000000000000000000000000000000000000000000000000000000z"),
                 "a checksum that is not hexadecimal", "sha256");
    checkRefused(damaged("\"bytes\": 200,", ""), "a file with no size", "bytes");
    checkRefused(damaged("\"bytes\": 200", "\"bytes\": 2.5"), "a size that is no whole number", "whole");
    checkRefused(damaged("\"bytes\": 200", "\"bytes\": 0"), "a size of nothing", "bytes");
    checkRefused(damaged("\"license\": \"Apache-2.0\"}", "\"license\": \"\"}"), "an empty license", "license");
    checkRefused(damaged("\"recipe\": \"img2img\"", "\"recipe\": \"inpaint\""), "an unknown recipe", "recipe");
    checkRefused(damaged("\"steps\": 12", "\"steps\": 0"), "no steps", "steps");
    checkRefused(damaged("\"cfg\": 4.5", "\"cfg\": 500"), "a cfg of 500", "cfg");
    checkRefused(damaged("\"strength\": 25,", "\"strength\": 25, \"negativeCfg\": \"high\","), "a negativeCfg that is text",
                 "negativeCfg");
    checkRefused(damaged("\"strength\": 25,", "\"strength\": 25, \"closeups\": [1],"), "close-ups that are no object",
                 "closeups");
    checkRefused(damaged("\"strength\": 25,", "\"strength\": 25, \"closeups\": {\"hand\": \"h\", \"size\": 500},"),
                 "a close-up size that is no multiple of 16", "multiple of 16");
    checkRefused(damaged("\"strength\": 25,", "\"strength\": 25, \"closeups\": {\"hand\": \"h\", \"denoise\": [0.7, 0.3]},"),
                 "a close-up denoise range turned round", "closeups");
    {
        // THE NEGATIVE PROMPT'S GUIDANCE and THE CLOSE-UPS (2026-12-13).
        EnhanceManifest withBoth;
        QString bothError;
        const bool bothRead = pose::readEnhanceManifest(
            damaged("\"strength\": 25,", "\"strength\": 25, \"cfg\": 1, \"negativeCfg\": 1.5, \"closeups\": {\"hand\": "
                                         "\"a hand\", \"foot\": \"a foot\", \"denoise\": [0.3, 0.5], \"size\": 640},"),
            withBoth, &bothError);
        const EnhanceRecipe& b = withBoth.defaults;
        check(bothRead && b.hasCloseups() && b.closeupHand == QLatin1String("a hand") && b.closeupFoot == QLatin1String("a foot")
                  && b.closeupSize == 640 && qAbs(b.closeupDenoiseFor(50) - 0.4) < 1e-12,
              "close-ups read: their prompts, size and denoise range", bothError);
        check(b.negativeTakesEffect() && b.cfgFor(QString()) == 1.0 && b.cfgFor(QStringLiteral("  ")) == 1.0
                  && b.cfgFor(QStringLiteral("spots")) == 1.5,
              "a model at cfg 1 with a negativeCfg: the negative counts, and a run with one is given 1.5");
        EnhanceRecipe plain;
        check(!plain.hasCloseups() && !plain.negativeTakesEffect() && plain.cfgFor(QStringLiteral("spots")) == 1.0,
              "a recipe with neither: no close-ups, and a negative prompt has no effect");
        EnhanceRecipe guided;
        guided.cfg = 4.0;
        check(guided.negativeTakesEffect() && guided.cfgFor(QStringLiteral("spots")) == 4.0,
              "a model run with guidance: the negative counts, at its own cfg");
    }
    checkRefused(damaged("\"sampler\": \"dpm++2m\"", "\"sampler\": \"rm -rf\""), "a sampler that is no name", "sampler");
    checkRefused(damaged("[0.2, 0.6]", "[0.6, 0.2]"), "a denoise range the wrong way round", "denoise");
    checkRefused(damaged("[0.2, 0.6]", "[0.2, 1.5]"), "a denoise over 1", "denoise");
    checkRefused(damaged("[0.2, 0.6]", "0.4"), "a denoise that is no pair", "denoise");
    checkRefused(damaged("\"strength\": 25", "\"strength\": 101"), "a strength over 100", "strength");
    checkRefused(damaged("\"maxPixels\": 262144", "\"maxPixels\": 100"), "a maxPixels of 100", "maxPixels");
    checkRefused(damaged("\"flashAttention\": false", "\"flashAttention\": 0"), "a flashAttention that is a number", "flashAttention");
    checkRefused(damaged("\"defaults\":", "\"settings\":"), "no defaults", "defaults");
    {
        EnhanceManifest manifest2;
        QString error2;
        pose::readEnhanceManifest(damaged("\"steps\": 12", "\"steps\": 0"), manifest2, &error2);
        check(error2.startsWith(QLatin1String("defaults:")), "a fault in the recipe is named with where it is", error2);
    }

    // The families.
    const QByteArray families = R"({
      "format": "posestudio.enhance-families", "version": 1,
      "families": {"fake": {"steps": 6, "prompt": "fake prompt"}, "other": {"recipe": "edit"}},
      "default": {"recipe": "img2img", "steps": 20, "cfg": 5, "sampler": "euler", "prompt": "default prompt",
                  "denoise": [0.3, 0.7]}
    })";
    pose::EnhanceFamilies table;
    check(pose::readEnhanceFamilies(families, table, &error), "a families file is read", error);
    const EnhanceRecipe fake = table.recipeFor(QStringLiteral("fake"));
    check(fake.steps == 6 && fake.prompt == QLatin1String("fake prompt") && fake.cfg == 5.0
              && fake.recipe == QLatin1String("img2img") && qAbs(fake.denoiseHigh - 0.7) < 1e-12,
          "a family's recipe is the default with the keys it names");
    check(table.recipeFor(QStringLiteral("unknown")).steps == 20
              && table.recipeFor(QStringLiteral("unknown")).prompt == QLatin1String("default prompt"),
          "a family it does not name gets the default");
    QByteArray noDefault = families;
    noDefault.replace("\"default\"", "\"fallback\"");
    check(!pose::readEnhanceFamilies(noDefault, table, &error) && error.contains(QLatin1String("default")),
          "a families file with no default is refused", error);

    // An override.
    EnhanceRecipe recipe = fake;
    pose::EnhanceOverride said;
    check(pose::applyEnhanceOverride(R"({"name": " Mine ", "steps": 4, "denoise": [0.1, 0.5],
                                          "textEncoder": "te.gguf", "vae": "sub/vae.safetensors"})",
                                     recipe, &said, &error),
          "an override is read", error);
    check(recipe.steps == 4 && qAbs(recipe.denoiseLow - 0.1) < 1e-12 && recipe.prompt == QLatin1String("fake prompt")
              && said.name == QLatin1String("Mine") && said.textEncoder == QLatin1String("te.gguf")
              && said.vae == QLatin1String("sub/vae.safetensors"),
          "it changes the keys it names and gives its name and files");
    recipe = fake;
    check(!pose::applyEnhanceOverride(R"({"steps": -3})", recipe, &said, &error) && recipe.steps == 6,
          "a damaged override is refused and changes nothing", error);

    // Every description shipped.
    section("the descriptions shipped (engines/enhance/models)");
    const QDir shipped(QStringLiteral(POSESTUDIO_ENHANCE_MODELS_SOURCE));
    const QStringList names = shipped.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    check(names.contains(QStringLiteral("families.json")) && names.size() >= 2,
          "the families' settings and at least one manifest are shipped");
    static const QRegularExpression pinned(
        QStringLiteral("^https://huggingface\\.co/[^/]+/[^/]+/resolve/[0-9a-f]{40}/"));
    for (const QString& name : names) {
        const QByteArray json = checktool::readFile(shipped.filePath(name));
        if (name == QLatin1String("families.json")) {
            pose::EnhanceFamilies shippedFamilies;
            check(pose::readEnhanceFamilies(json, shippedFamilies, &error)
                      && shippedFamilies.byFamily.contains(QStringLiteral("SDXL"))
                      && shippedFamilies.byFamily.contains(QStringLiteral("SD 1.x"))
                      && shippedFamilies.byFamily.contains(QStringLiteral("Flux")),
                  "families.json is read and has SDXL, SD 1.x and Flux", error);
            continue;
        }
        EnhanceManifest m;
        const bool ok = pose::readEnhanceManifest(json, m, &error);
        check(ok, QStringLiteral("%1 is read").arg(name), error);
        if (!ok)
            continue;
        check(name == m.id + QStringLiteral(".json"), QStringLiteral("%1 is named after its id").arg(name));
        bool allPinned = true;
        bool allLicensed = true;
        for (const EnhanceModelFile& f : m.files) {
            allPinned = allPinned && pinned.match(f.url).hasMatch();
            allLicensed = allLicensed && !f.license.isEmpty() && !f.source.isEmpty();
        }
        check(allPinned, QStringLiteral("%1: every file is fetched from a commit of its repository").arg(name));
        check(allLicensed, QStringLiteral("%1: every file says its license and where it comes from").arg(name));
        check(m.file(QStringLiteral("textEncoder")) != nullptr && m.file(QStringLiteral("vae")) != nullptr,
              QStringLiteral("%1: a text encoder and a VAE come with it").arg(name));
    }
    EnhanceManifest klein;
    const bool kleinRead =
        pose::readEnhanceManifest(checktool::readFile(shipped.filePath(QStringLiteral("flux2-klein-4b.json"))), klein, &error);
    check(kleinRead && klein.family == QLatin1String("Flux.2 klein") && klein.defaults.recipe == QLatin1String("edit")
              && klein.defaults.steps == 8 && klein.defaults.strength == 50
              && qAbs(klein.defaults.denoiseFor(50) - 0.6) < 1e-12 && klein.totalBytes() == 5125780750ll,
          "the standard model: FLUX.2 klein 4B, edit, 8 steps, Strength 50 = denoise 0.6, 4.77 GiB",
          QStringLiteral("%1 bytes").arg(klein.totalBytes()));
    check(kleinRead && klein.defaults.hasCloseups() && klein.defaults.closeupSize == 512
              && qAbs(klein.defaults.closeupDenoiseFor(50) - 0.5) < 1e-12 && klein.defaults.negative.isEmpty()
              && klein.defaults.cfgFor(QStringLiteral("spots")) == 1.5,
          "the standard model makes close-ups (512, denoise 0.5 at Strength 50) and takes a negative prompt at cfg 1.5, "
          "with none of its own");
    bool apache = kleinRead;
    for (const EnhanceModelFile& f : klein.files)
        apache = apache && f.license == QLatin1String("Apache-2.0");
    check(apache, "every file of the standard model is Apache 2.0");
}

// ---- the store and the prober -----------------------------------------------------------------------

struct Probes {
    QHash<QString, EnhanceProbeResult> byFile;
    QStringList order;
    bool finished = false;
    QString problem;
};

/// Probes @p files with a fresh prober over the test helper; what it reported.
Probes probe(const QStringList& files, int fileTimeoutMs = 20000, const QString& program = fakePath(),
             int startTimeoutMs = 20000, int* helperStarts = nullptr)
{
    Probes heard;
    EnhanceProber prober;
    prober.setProgram(program);
    prober.setFileTimeoutMs(fileTimeoutMs);
    prober.setStartTimeoutMs(startTimeoutMs);
    QObject::connect(&prober, &EnhanceProber::probed, [&](const QString& file, const EnhanceProbeResult& r) {
        heard.byFile.insert(file, r);
        heard.order << file;
    });
    QObject::connect(&prober, &EnhanceProber::finished, [&](const QString& problem) {
        heard.finished = true;
        heard.problem = problem;
    });
    prober.start(files);
    check(heard.order.isEmpty() && !heard.finished, "a prober reports nothing from inside start()");
    waitFor([&] { return heard.finished; }, 60000);
    if (helperStarts != nullptr)
        *helperStarts = prober.helperStarts();
    return heard;
}

const EnhanceModelChoice* choiceOf(const QVector<EnhanceModelChoice>& choices, const QString& key)
{
    for (const EnhanceModelChoice& c : choices) {
        if (c.key == key)
            return &c;
    }
    return nullptr;
}

void checkStore(const QString& root)
{
    section("the store and the prober");
    const QString manifests = QDir(root).filePath(QStringLiteral("descriptions"));
    const QString standard = QDir(root).filePath(QStringLiteral("standard models"));
    const QString user = QDir(root).filePath(QStringLiteral("My Library/AI Models"));
    const QString cache = QDir(root).filePath(QStringLiteral("state/probes.json"));

    // The descriptions: a manifest of the "fake" family, its files small.
    const QByteArray te(300, 't');
    const QByteArray vae(200, 'v');
    const QByteArray model(500, 'm');
    const QString manifest = QStringLiteral(R"({
      "format": "posestudio.enhance-model", "version": 1, "id": "fake-test", "name": "Fake Standard",
      "family": "fake",
      "files": [
        {"role": "diffusion", "name": "fake-model.gguf", "url": "https://example.com/a", "sha256": "%1", "bytes": %2, "license": "MIT"},
        {"role": "textEncoder", "name": "fake-te.gguf", "url": "https://example.com/b", "sha256": "%3", "bytes": %4, "license": "MIT"},
        {"role": "vae", "name": "fake-vae.safetensors", "url": "https://example.com/c", "sha256": "%5", "bytes": %6, "license": "MIT"}
      ],
      "defaults": {"recipe": "edit", "steps": 8}
    })")
                                 .arg(sha256(model)).arg(model.size())
                                 .arg(sha256(te)).arg(te.size())
                                 .arg(sha256(vae)).arg(vae.size());
    writeBytes(QDir(manifests).filePath(QStringLiteral("fake-test.json")), manifest.toUtf8());
    // (No settings for the "fake" family yet: its standard model's are taken.)
    writeBytes(QDir(manifests).filePath(QStringLiteral("families.json")), R"({
      "format": "posestudio.enhance-families", "version": 1,
      "families": {"other": {"steps": 12}},
      "default": {"recipe": "img2img", "steps": 20}
    })");
    writeBytes(QDir(manifests).filePath(QStringLiteral("broken.json")), "{ not json");
    writeBytes(QDir(manifests).filePath(QStringLiteral("future.json")),
               QByteArray(kSoundManifest).replace("\"version\": 1", "\"version\": 9"));

    // The user's folder: two models, a text encoder alone, a LoRA, and what is passed over.
    const QString whole = QDir(user).filePath(QStringLiteral("Whole Checkpoint.safetensors"));
    const QString diffusionOnly = QDir(user).filePath(QStringLiteral("Diffusion Only.gguf"));
    const QString textEncoder = QDir(user).filePath(QStringLiteral("clip.safetensors"));
    const QString lora = QDir(user).filePath(QStringLiteral("sub folder/my lora.safetensors"));
    QDir().mkpath(QDir(user).filePath(QStringLiteral("sub folder")));
    QDir().mkpath(QDir(user).filePath(QStringLiteral(".drafts")));
    QDir().mkpath(QDir(user).filePath(QStringLiteral("a/b/c/d/e")));
    bool written = testmodels::writeSafetensors(whole.toStdWString(), testmodels::wholeCheckpoint())
                   && testmodels::writeGguf(diffusionOnly.toStdWString(), testmodels::diffusionOnly(), "flux")
                   && testmodels::writeSafetensors(textEncoder.toStdWString(), testmodels::textEncoderAlone())
                   && testmodels::writeSafetensors(lora.toStdWString(), testmodels::lora())
                   && testmodels::writeGguf(QDir(user).filePath(QStringLiteral(".drafts/hidden.gguf")).toStdWString(),
                                            testmodels::diffusionOnly(), "flux")
                   && testmodels::writeGguf(QDir(user).filePath(QStringLiteral("a/b/c/d/e/too deep.gguf")).toStdWString(),
                                            testmodels::diffusionOnly(), "flux")
                   && testmodels::writeGguf(QDir(user).filePath(QStringLiteral("a/b/c/d/four deep.gguf")).toStdWString(),
                                            testmodels::diffusionOnly(), "flux");
    written = written && writeBytes(QDir(user).filePath(QStringLiteral("notes.txt")), "not a model")
              && writeBytes(QDir(user).filePath(QStringLiteral("Diffusion Only.json")),
                            R"({"name": "My Model", "steps": 6, "denoise": [0.2, 0.5]})");
    check(written, "the test folders are written");
    const QString fourDeep = PathRules::cleanedPath(QDir(user).filePath(QStringLiteral("a/b/c/d/four deep.gguf")));

    EnhanceModelStore::Folders folders;
    folders.manifests = manifests;
    folders.standard = standard;
    folders.user = {user, QDir(root).filePath(QStringLiteral("a folder that is not there"))};
    folders.probeCache = cache;
    folders.probeStamp = QStringLiteral("test 1");
    EnhanceModelStore store(folders);
    store.refresh();

    check(store.manifests().size() == 1 && store.manifest(QStringLiteral("fake-test")) != nullptr,
          "the sound manifest is read");
    const QString problems = store.problems().join(QLatin1Char('\n'));
    check(problems.contains(QLatin1String("broken.json")) && problems.contains(QLatin1String("future.json"))
              && problems.contains(QLatin1String("newer")),
          "a broken manifest and a newer one are reported, not read", problems);
    check(store.families().recipeFor(QStringLiteral("other")).steps == 12
              && store.families().recipeFor(QStringLiteral("fake")).steps == 20,
          "the families are read");

    const QStringList found = store.userFiles();
    const QStringList expectFound = {PathRules::cleanedPath(textEncoder), PathRules::cleanedPath(diffusionOnly),
                                     fourDeep, PathRules::cleanedPath(lora), PathRules::cleanedPath(whole)};
    QStringList sortedFound = found;
    QStringList sortedExpected = expectFound;
    sortedFound.sort();
    sortedExpected.sort();
    check(sortedFound == sortedExpected,
          "the user's folder: model files four folders deep, hidden and too deep ones and other files passed over",
          found.join(QStringLiteral(" | ")));
    check(store.unprobedFiles().size() == found.size(), "none has been read yet");

    // Probe them.
    const Probes heard = probe(store.unprobedFiles());
    check(heard.finished && heard.problem.isEmpty() && heard.order == store.unprobedFiles(),
          "the prober reports each file, in turn, and finishes", heard.problem);
    const EnhanceProbeResult wholeResult = heard.byFile.value(PathRules::cleanedPath(whole));
    const EnhanceProbeResult diffusionResult = heard.byFile.value(PathRules::cleanedPath(diffusionOnly));
    const EnhanceProbeResult encoderResult = heard.byFile.value(PathRules::cleanedPath(textEncoder));
    const EnhanceProbeResult loraResult = heard.byFile.value(PathRules::cleanedPath(lora));
    check(wholeResult.ok && wholeResult.complete && wholeResult.family == QLatin1String("fake"),
          "a whole checkpoint is a model that carries its text encoder and VAE");
    check(diffusionResult.ok && !diffusionResult.complete && diffusionResult.diffusion && !diffusionResult.textEncoder
              && !diffusionResult.vae,
          "a diffusion-only file is a model that carries neither");
    check(!encoderResult.ok && encoderResult.error.contains(QLatin1String("text encoder")),
          "a text encoder alone is no model, and says so", encoderResult.error);
    check(!loraResult.ok && loraResult.error.contains(QLatin1String("LoRA")), "a LoRA is no model, and says so",
          loraResult.error);
    for (auto it = heard.byFile.constBegin(); it != heard.byFile.constEnd(); ++it)
        store.setProbeResult(it.key(), it.value());
    check(store.unprobedFiles().isEmpty(), "with the results recorded, nothing is left to read");

    // The choices.
    QVector<EnhanceModelChoice> choices = store.choices();
    const EnhanceModelChoice* standardChoice = choiceOf(choices, QStringLiteral("standard:fake-test"));
    const EnhanceModelChoice* wholeChoice = choiceOf(choices, PathRules::cleanedPath(whole));
    const EnhanceModelChoice* diffusionChoice = choiceOf(choices, PathRules::cleanedPath(diffusionOnly));
    check(choices.size() == 4, "the picker lists the standard model and the three model files",
          QString::number(choices.size()));
    check(standardChoice != nullptr && !standardChoice->ready && standardChoice->missingBytes == 1000
              && standardChoice->name == QLatin1String("Fake Standard") && standardChoice->recipe.steps == 8,
          "the standard model, not downloaded: its bytes to fetch and its own recipe");
    check(wholeChoice != nullptr && wholeChoice->ready && wholeChoice->name == QLatin1String("Whole Checkpoint")
              && wholeChoice->recipe.steps == 8 && wholeChoice->recipe.recipe == QLatin1String("edit")
              && wholeChoice->model.textEncoder.isEmpty() && wholeChoice->model.vae.isEmpty(),
          "the whole checkpoint runs as it is, under its file's name, with the recipe of its family's "
          "standard model (the settings name none for the family)");
    check(diffusionChoice != nullptr && !diffusionChoice->ready && diffusionChoice->name == QLatin1String("My Model")
              && diffusionChoice->recipe.steps == 6 && qAbs(diffusionChoice->recipe.denoiseHigh - 0.5) < 1e-12
              && diffusionChoice->manifestId == QLatin1String("fake-test") && diffusionChoice->missingBytes == 500
              && diffusionChoice->note.contains(QLatin1String("not downloaded")),
          "the diffusion-only file: its override's name and recipe, waiting for the standard model's text encoder and VAE",
          diffusionChoice != nullptr ? diffusionChoice->note : QString());

    // The standard model's text encoder and VAE downloaded (here: written at their size).
    writeBytes(QDir(standard).filePath(QStringLiteral("fake-te.gguf")), te);
    writeBytes(QDir(standard).filePath(QStringLiteral("fake-vae.safetensors")), vae);
    writeBytes(QDir(standard).filePath(QStringLiteral("fake-model.gguf")), model.left(100));  // half done
    choices = store.choices();
    diffusionChoice = choiceOf(choices, PathRules::cleanedPath(diffusionOnly));
    standardChoice = choiceOf(choices, QStringLiteral("standard:fake-test"));
    check(diffusionChoice != nullptr && diffusionChoice->ready
              && PathRules::samePath(diffusionChoice->model.textEncoder, QDir(standard).filePath(QStringLiteral("fake-te.gguf")))
              && PathRules::samePath(diffusionChoice->model.vae, QDir(standard).filePath(QStringLiteral("fake-vae.safetensors"))),
          "with them there, the diffusion-only file runs with the standard model's text encoder and VAE");
    check(standardChoice != nullptr && !standardChoice->ready && standardChoice->missingBytes == 500,
          "a standard file not at its size is not installed");
    writeBytes(QDir(standard).filePath(QStringLiteral("fake-model.gguf")), model);
    choices = store.choices();
    standardChoice = choiceOf(choices, QStringLiteral("standard:fake-test"));
    check(standardChoice != nullptr && standardChoice->ready && standardChoice->missingBytes == 0
              && PathRules::samePath(standardChoice->model.diffusion, QDir(standard).filePath(QStringLiteral("fake-model.gguf"))),
          "with every file at its size, the standard model is installed");

    // Settings for the family win over its standard model's.
    writeBytes(QDir(manifests).filePath(QStringLiteral("families.json")), R"({
      "format": "posestudio.enhance-families", "version": 1,
      "families": {"fake": {"steps": 12}},
      "default": {"recipe": "img2img", "steps": 20}
    })");
    store.refresh();
    choices = store.choices();
    wholeChoice = choiceOf(choices, PathRules::cleanedPath(whole));
    check(wholeChoice != nullptr && wholeChoice->recipe.steps == 12 && wholeChoice->recipe.recipe == QLatin1String("img2img"),
          "settings the families file gives the family win over its standard model's");

    // An override that names the parts itself, and one that cannot be read.
    writeBytes(QDir(user).filePath(QStringLiteral("own parts/te.gguf")), "x");
    const QString ownParts = QDir(user).filePath(QStringLiteral("own parts/Own Parts.gguf"));
    testmodels::writeGguf(ownParts.toStdWString(), testmodels::diffusionOnly(), "flux");
    writeBytes(QDir(user).filePath(QStringLiteral("own parts/Own Parts.json")),
               R"({"textEncoder": "te.gguf", "vae": "no such vae.safetensors"})");
    const QString badOverride = QDir(user).filePath(QStringLiteral("Bad Settings.gguf"));
    testmodels::writeGguf(badOverride.toStdWString(), testmodels::diffusionOnly(), "flux");
    writeBytes(QDir(user).filePath(QStringLiteral("Bad Settings.json")), R"({"steps": "many"})");
    store.refresh();
    // (The text encoder its settings name is a model file of the folder too: it is read, and is none.)
    check(store.unprobedFiles().size() == 3, "a refresh finds the new files, and only they are to be read",
          store.unprobedFiles().join(QStringLiteral(" | ")));
    const Probes more = probe(store.unprobedFiles());
    for (auto it = more.byFile.constBegin(); it != more.byFile.constEnd(); ++it)
        store.setProbeResult(it.key(), it.value());
    choices = store.choices();
    const EnhanceModelChoice* own = choiceOf(choices, PathRules::cleanedPath(ownParts));
    const EnhanceModelChoice* bad = choiceOf(choices, PathRules::cleanedPath(badOverride));
    check(own != nullptr && !own->ready && own->note.contains(QLatin1String("no such vae")),
          "a part its override names that is not there: it cannot run, and says which", own != nullptr ? own->note : QString());
    writeBytes(QDir(user).filePath(QStringLiteral("own parts/no such vae.safetensors")), "y");
    choices = store.choices();
    own = choiceOf(choices, PathRules::cleanedPath(ownParts));
    bad = choiceOf(choices, PathRules::cleanedPath(badOverride));
    check(own != nullptr && own->ready && own->manifestId.isEmpty()
              && own->model.textEncoder.endsWith(QLatin1String("own parts/te.gguf")),
          "with both there it runs with them, borrowing nothing");
    check(bad != nullptr && !bad->ready && bad->note.contains(QLatin1String("Bad Settings.json")),
          "a settings file that cannot be read: listed, and not run with settings it was not given",
          bad != nullptr ? bad->note : QString());

    // The cache. (The VAE just written is a model file of the folder too: read first.)
    store.refresh();
    const Probes last = probe(store.unprobedFiles());
    for (auto it = last.byFile.constBegin(); it != last.byFile.constEnd(); ++it)
        store.setProbeResult(it.key(), it.value());
    check(store.unprobedFiles().isEmpty() && last.order.size() == 1, "the VAE written is read, and is no model");
    QString error;
    QFile::remove(cache);
    qputenv("POSESTUDIO_IK_SCRIPT", "a script");
    check(store.saveProbeCache(&error) && !QFileInfo::exists(cache), "in a scripted run the cache is not written");
    checktool::unsetEnvironment("POSESTUDIO_IK_SCRIPT");
    check(store.saveProbeCache(&error) && QFileInfo::exists(cache), "the cache is written", error);
    EnhanceModelStore again(folders);
    again.refresh();
    check(again.unprobedFiles().isEmpty() && again.choices().size() == store.choices().size(),
          "a new store reads it: nothing to read again, the same choices");
    QThread::msleep(20);
    testmodels::writeSafetensors(whole.toStdWString(), testmodels::textEncoderAlone());
    again.refresh();
    check(again.unprobedFiles() == QStringList{PathRules::cleanedPath(whole)}, "a file that changed is read again");
    EnhanceModelStore::Folders newer = folders;
    newer.probeStamp = QStringLiteral("test 2");
    EnhanceModelStore underNewer(newer);
    underNewer.refresh();
    check(underNewer.unprobedFiles().size() == underNewer.userFiles().size(),
          "under another PoseStudio every file is read again");

    // ONE MODELS FOLDER (2026-12-12): the standard model's files at its top and the user's own
    // models in it, side by side.
    section("one folder for every model");
    const QString oneFolder = QDir(root).filePath(QStringLiteral("one folder"));
    QDir().mkpath(oneFolder);
    writeBytes(QDir(oneFolder).filePath(QStringLiteral("fake-model.gguf")), model);
    writeBytes(QDir(oneFolder).filePath(QStringLiteral("fake-te.gguf")), te);
    writeBytes(QDir(oneFolder).filePath(QStringLiteral("fake-vae.safetensors")), vae);
    // (A model of the user's under a standard file's name, in a folder of its own: the user's.)
    const QString sameName = QDir(oneFolder).filePath(QStringLiteral("mine/fake-model.gguf"));
    const QString styleLora = QDir(oneFolder).filePath(QStringLiteral("loras/style.safetensors"));
    const QString partsModel = QDir(oneFolder).filePath(QStringLiteral("parts/Mine Too.gguf"));
    const QString partsEncoder = QDir(oneFolder).filePath(QStringLiteral("parts/encoder.safetensors"));
    check(testmodels::writeGguf(sameName.toStdWString(), testmodels::wholeCheckpoint(), "flux")
              && testmodels::writeSafetensors(styleLora.toStdWString(), testmodels::lora())
              && testmodels::writeGguf(partsModel.toStdWString(), testmodels::diffusionOnly(), "flux")
              && testmodels::writeSafetensors(partsEncoder.toStdWString(), testmodels::textEncoderAlone())
              && writeBytes(QDir(oneFolder).filePath(QStringLiteral("parts/Mine Too.json")),
                            R"({"textEncoder": "encoder.safetensors"})"),
          "the models folder is written");
    EnhanceModelStore::Folders single;
    single.manifests = manifests;
    single.standard = oneFolder;
    single.user = {oneFolder};
    single.probeStamp = QStringLiteral("test 1");
    EnhanceModelStore oneStore(single);
    oneStore.refresh();
    QStringList oneFound = oneStore.userFiles();
    oneFound.sort();
    QStringList oneExpected = {PathRules::cleanedPath(sameName), PathRules::cleanedPath(styleLora),
                               PathRules::cleanedPath(partsModel), PathRules::cleanedPath(partsEncoder)};
    oneExpected.sort();
    check(oneFound == oneExpected,
          "the standard model's files at the folder's top are no files of the user's; the same name in a folder of "
          "the user's is",
          oneFound.join(QStringLiteral(" | ")));
    const Probes oneHeard = probe(oneStore.unprobedFiles());
    for (auto it = oneHeard.byFile.constBegin(); it != oneHeard.byFile.constEnd(); ++it)
        oneStore.setProbeResult(it.key(), it.value());
    const QVector<EnhanceModelChoice> oneChoices = oneStore.choices();
    const EnhanceModelChoice* oneStandard = choiceOf(oneChoices, QStringLiteral("standard:fake-test"));
    check(oneStandard != nullptr && oneStandard->ready
              && PathRules::samePath(oneStandard->model.diffusion, QDir(oneFolder).filePath(QStringLiteral("fake-model.gguf"))),
          "the standard model is installed from the folder's top");
    check(oneChoices.size() == 3 && choiceOf(oneChoices, PathRules::cleanedPath(sameName)) != nullptr
              && choiceOf(oneChoices, PathRules::cleanedPath(partsModel)) != nullptr,
          "the list: the standard model and the user's two models, once each", QString::number(oneChoices.size()));
    const QVector<EnhanceRefusedFile> refused = oneStore.refusedFiles();
    check(refused.size() == 1 && PathRules::samePath(refused.front().path, styleLora)
              && refused.front().reason.contains(QLatin1String("LoRA")),
          "the files that are no models: the LoRA, with its reason — not the text encoder a model's settings name",
          refused.isEmpty() ? QString() : refused.front().path + QStringLiteral(": ") + refused.front().reason);

    // The default folders.
    const QString myModels = QDir(root).filePath(QStringLiteral("My Models"));
    const EnhanceModelStore::Folders defaults = EnhanceModelStore::defaultFolders(
        myModels, {QDir(root).filePath(QStringLiteral("other")), myModels + QStringLiteral("/"), QString()});
    check(defaults.user.size() == 2 && PathRules::samePath(defaults.standard, myModels)
              && PathRules::samePath(defaults.user.at(0), myModels) && defaults.user.at(1).endsWith(QLatin1String("other"))
              && defaults.manifests.endsWith(QLatin1String("engines/enhance/models")),
          "the default folders: the models folder named is the standard folder and the first user folder, the others "
          "after it without repeats",
          defaults.user.join(QStringLiteral(" | ")));
    const EnhanceModelStore::Folders unnamed = EnhanceModelStore::defaultFolders(QString());
    check(PathRules::samePath(unnamed.standard, EnhanceModelStore::defaultModelsFolder())
              && unnamed.standard.endsWith(QLatin1String("AI Models")) && unnamed.user == QStringList{unnamed.standard},
          "with none named, the default models folder, and it alone", unnamed.standard);
    qputenv("POSESTUDIO_ENHANCE_MODELS_DIR", QDir(root).filePath(QStringLiteral("elsewhere")).toUtf8());
    check(EnhanceModelStore::defaultFolders(QString(), {}).standard.endsWith(QLatin1String("elsewhere")),
          "POSESTUDIO_ENHANCE_MODELS_DIR names the standard folder");
    checktool::unsetEnvironment("POSESTUDIO_ENHANCE_MODELS_DIR");

    // The prober when things go wrong.
    section("the prober when the helper fails");
    const QString crashFile = QDir(root).filePath(QStringLiteral("crashme.gguf"));
    const QString hangFile = QDir(root).filePath(QStringLiteral("hangme.gguf"));
    testmodels::writeGguf(crashFile.toStdWString(), testmodels::diffusionOnly(), "flux");
    testmodels::writeGguf(hangFile.toStdWString(), testmodels::diffusionOnly(), "flux");
    qputenv("POSESTUDIO_ENHANCE_FAKE_PROBE_CRASH", "crashme");
    qputenv("POSESTUDIO_ENHANCE_FAKE_PROBE_HANG", "hangme");
    int starts = 0;
    const Probes rough = probe({crashFile, diffusionOnly, hangFile, fourDeep}, 1500, fakePath(), 20000, &starts);
    checktool::unsetEnvironment("POSESTUDIO_ENHANCE_FAKE_PROBE_CRASH");
    checktool::unsetEnvironment("POSESTUDIO_ENHANCE_FAKE_PROBE_HANG");
    check(rough.finished && rough.problem.isEmpty() && rough.order.size() == 4, "every file is reported",
          rough.problem);
    check(!rough.byFile.value(crashFile).ok && rough.byFile.value(crashFile).error.contains(QLatin1String("stopped")),
          "a file the helper dies reading is no model, and says so", rough.byFile.value(crashFile).error);
    check(!rough.byFile.value(hangFile).ok && rough.byFile.value(hangFile).error.contains(QLatin1String("longer than")),
          "a file the helper takes too long over is no model, and says so", rough.byFile.value(hangFile).error);
    check(rough.byFile.value(diffusionOnly).ok && rough.byFile.value(fourDeep).ok && starts == 3,
          "a new helper reads the files after each", QStringLiteral("%1 helpers").arg(starts));

    const Probes missing = probe({whole}, 20000, QDir(root).filePath(QStringLiteral("no helper here.exe")));
    check(missing.finished && missing.order.isEmpty() && missing.problem.contains(QLatin1String("no AI Enhance engine")),
          "with no helper, nothing is reported and the batch says why", missing.problem);
    qputenv("POSESTUDIO_ENHANCE_FAKE_MUTE", "1");
    const Probes mute = probe({whole}, 20000, fakePath(), 800);
    checktool::unsetEnvironment("POSESTUDIO_ENHANCE_FAKE_MUTE");
    check(mute.finished && mute.order.isEmpty() && mute.problem.contains(QLatin1String("did not start")),
          "a helper that never says ready gives the batch up", mute.problem);
}

// ---- the downloader ---------------------------------------------------------------------------------

/// A small HTTP/1.1 server: one response a connection, ranges, redirects, cut and slow bodies.
class TestServer {
public:
    struct Route {
        QByteArray body;
        bool ranges = true;
        int status = 200;           ///< another status: sent with no body
        QByteArray redirectTo;      ///< a path: 302 there
        qint64 cutAt = -1;          ///< the body stops at this byte of the file...
        int cutTimes = 0;           ///< ...in this many responses, and the connection closes
        int chunk = 0;              ///< sent this many bytes at a time...
        int chunkDelayMs = 0;       ///< ...this far apart (a slow server)
        qint64 stallAfter = -1;     ///< after this byte of the file, nothing more is sent
    };
    struct Seen {
        QByteArray path;
        QByteArray range;
    };

    TestServer()
    {
        QObject::connect(&m_server, &QTcpServer::newConnection, [this] {
            while (QTcpSocket* socket = m_server.nextPendingConnection())
                accept(socket);
        });
    }

    bool listen() { return m_server.listen(QHostAddress::LocalHost); }
    QString url(const QByteArray& path) const
    {
        return QStringLiteral("http://127.0.0.1:%1%2").arg(m_server.serverPort()).arg(QString::fromLatin1(path));
    }
    QString closedUrl() const { return QStringLiteral("http://127.0.0.1:1/x"); }

    QHash<QByteArray, Route> routes;
    QVector<Seen> seen;

    int requestsFor(const QByteArray& path) const
    {
        int n = 0;
        for (const Seen& s : seen)
            n += s.path == path ? 1 : 0;
        return n;
    }

private:
    void accept(QTcpSocket* socket)
    {
        auto buffer = std::make_shared<QByteArray>();
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
            buffer->append(socket->readAll());
            if (!buffer->contains("\r\n\r\n") || socket->property("answered").toBool())
                return;
            socket->setProperty("answered", true);
            answer(socket, *buffer);
        });
    }

    static void sendHead(QTcpSocket* socket, const QByteArray& statusLine, const QList<QByteArray>& headers)
    {
        QByteArray head = "HTTP/1.1 " + statusLine + "\r\n";
        for (const QByteArray& h : headers)
            head += h + "\r\n";
        head += "Connection: close\r\n\r\n";
        socket->write(head);
    }

    void answer(QTcpSocket* socket, const QByteArray& request)
    {
        const QList<QByteArray> lines = request.left(request.indexOf("\r\n\r\n")).split('\n');
        const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
        Seen s;
        s.path = first.value(1);
        for (const QByteArray& line : lines) {
            if (line.toLower().startsWith("range:"))
                s.range = line.mid(6).trimmed();
        }
        seen.push_back(s);

        if (!routes.contains(s.path)) {
            sendHead(socket, "404 Not Found", {"Content-Length: 0"});
            socket->disconnectFromHost();
            return;
        }
        Route& route = routes[s.path];
        if (!route.redirectTo.isEmpty()) {
            sendHead(socket, "302 Found", {"Location: " + url(route.redirectTo).toLatin1(), "Content-Length: 0"});
            socket->disconnectFromHost();
            return;
        }
        if (route.status != 200) {
            sendHead(socket, QByteArray::number(route.status) + " Status", {"Content-Length: 0"});
            socket->disconnectFromHost();
            return;
        }
        const qint64 size = route.body.size();
        qint64 from = 0;
        if (route.ranges && s.range.startsWith("bytes=")) {
            from = s.range.mid(6, s.range.indexOf('-') - 6).toLongLong();
            if (from >= size) {
                sendHead(socket, "416 Range Not Satisfiable", {"Content-Range: bytes */" + QByteArray::number(size), "Content-Length: 0"});
                socket->disconnectFromHost();
                return;
            }
            sendHead(socket, "206 Partial Content",
                     {"Content-Range: bytes " + QByteArray::number(from) + "-" + QByteArray::number(size - 1) + "/"
                          + QByteArray::number(size),
                      "Content-Length: " + QByteArray::number(size - from)});
        } else {
            sendHead(socket, "200 OK", {"Content-Length: " + QByteArray::number(size)});
        }
        qint64 end = size;
        if (route.cutTimes > 0 && route.cutAt > from) {
            --route.cutTimes;
            end = route.cutAt;
        }
        const bool stall = route.stallAfter >= 0 && route.stallAfter > from;
        if (stall)
            end = qMin(end, route.stallAfter);
        const QByteArray body = route.body.mid(int(from), int(end - from));
        if (route.chunk <= 0) {
            socket->write(body);
            if (!stall)
                socket->disconnectFromHost();
            return;
        }
        // Slow: a chunk at a time.
        auto offset = std::make_shared<qint64>(0);
        QPointer<QTcpSocket> guarded(socket);
        auto* timer = new QTimer(socket);
        const int chunk = route.chunk;
        QObject::connect(timer, &QTimer::timeout, socket, [guarded, timer, offset, body, chunk, stall] {
            if (!guarded)
                return;
            if (*offset >= body.size()) {
                timer->stop();
                if (!stall)
                    guarded->disconnectFromHost();
                return;
            }
            guarded->write(body.mid(int(*offset), chunk));
            *offset += chunk;
        });
        timer->start(route.chunkDelayMs);
    }

    QTcpServer m_server;
};

struct Heard {
    bool finished = false;
    bool failed = false;
    QString message;
    int verifying = 0;
    qint64 lastDone = -1;
    qint64 lastTotal = -1;
    bool backwards = false;
    bool ended() const { return finished || failed; }
};

/// Connects a fresh record to @p downloader (the previous connections dropped).
std::shared_ptr<Heard> listen(EnhanceDownloader& downloader)
{
    downloader.disconnect();
    auto heard = std::make_shared<Heard>();
    QObject::connect(&downloader, &EnhanceDownloader::finished, [heard] { heard->finished = true; });
    QObject::connect(&downloader, &EnhanceDownloader::failed, [heard](const QString& m) {
        heard->failed = true;
        heard->message = m;
    });
    QObject::connect(&downloader, &EnhanceDownloader::verifying, [heard](const QString&) { ++heard->verifying; });
    QObject::connect(&downloader, &EnhanceDownloader::progress, [heard](qint64 done, qint64 total, const QString&) {
        if (done < heard->lastDone && total == heard->lastTotal)
            heard->backwards = true;
        heard->lastDone = done;
        heard->lastTotal = total;
    });
    return heard;
}

EnhanceModelFile fileOf(const QString& role, const QString& name, const QString& url, const QByteArray& bytes)
{
    EnhanceModelFile f;
    f.role = role;
    f.name = name;
    f.url = url;
    f.sha256 = sha256(bytes);
    f.bytes = bytes.size();
    f.license = QStringLiteral("test");
    return f;
}

/// Starts @p manifest into @p folder and waits for its end.
std::shared_ptr<Heard> download(EnhanceDownloader& downloader, const EnhanceManifest& manifest, const QString& folder,
                                int ms = 30000)
{
    auto heard = listen(downloader);
    downloader.start(manifest, folder);
    check(!heard->ended(), "a download says nothing from inside start()");
    waitFor([&] { return heard->ended(); }, ms);
    return heard;
}

void checkDownloader(const QString& root)
{
    section("the downloader");
    TestServer server;
    if (!check(server.listen(), "the test server listens on 127.0.0.1"))
        return;
    const QByteArray a = randomBytes(1200 * 1024, 1);
    const QByteArray b = randomBytes(600 * 1024, 2);
    const QByteArray c = randomBytes(300 * 1024, 3);
    server.routes.insert("/a", {a});
    server.routes.insert("/b", {b});
    server.routes.insert("/c", {c});
    EnhanceManifest manifest;
    manifest.id = QStringLiteral("test");
    manifest.files = {fileOf(QStringLiteral("diffusion"), QStringLiteral("a.gguf"), server.url("/a"), a),
                      fileOf(QStringLiteral("textEncoder"), QStringLiteral("b.gguf"), server.url("/b"), b),
                      fileOf(QStringLiteral("vae"), QStringLiteral("c.safetensors"), server.url("/c"), c)};
    const QString folder = QDir(root).filePath(QStringLiteral("Standard Models Ω"));
    auto has = [&](const QString& name, const QByteArray& bytes) {
        return checktool::readFile(QDir(folder).filePath(name)) == bytes;
    };
    auto partialSize = [&](const QString& name) {
        return QFileInfo(QDir(folder).filePath(EnhanceDownloader::partialName(name))).size();
    };
    auto noPartials = [&] {
        return QDir(folder).entryList({QStringLiteral("*.partial")}, QDir::Files).isEmpty();
    };

    EnhanceDownloader downloader;
    downloader.setRetries(3, 0);

    // A fresh download.
    auto heard = download(downloader, manifest, folder);
    check(heard->finished && !heard->failed, "a fresh download finishes", heard->message);
    check(has(QStringLiteral("a.gguf"), a) && has(QStringLiteral("b.gguf"), b) && has(QStringLiteral("c.safetensors"), c)
              && noPartials(),
          "every file is there, byte for byte, under its name, and no partial file is left");
    check(heard->verifying == 3 && heard->lastDone == heard->lastTotal && heard->lastTotal == a.size() + b.size() + c.size()
              && !heard->backwards,
          "each file is checked; the progress ends at the whole, never going back");
    check(downloader.requests() == 3 && !downloader.busy(), "one request a file");

    // Files there already.
    heard = download(downloader, manifest, folder);
    check(heard->finished && downloader.requests() == 3 && heard->verifying == 0,
          "files there already are neither fetched nor read again");

    // A connection cut, continued by a retry.
    QFile::remove(QDir(folder).filePath(QStringLiteral("a.gguf")));
    server.routes["/a"].cutAt = 400000;
    server.routes["/a"].cutTimes = 1;
    server.seen.clear();
    heard = download(downloader, manifest, folder);
    check(heard->finished && has(QStringLiteral("a.gguf"), a), "a connection cut is continued and the file is whole",
          heard->message);
    check(server.seen.size() == 2 && server.seen.at(1).range == "bytes=400000-",
          "the second request asks for the bytes from where the first stopped",
          server.seen.size() == 2 ? QString::fromLatin1(server.seen.at(1).range) : QString::number(server.seen.size()));

    // Cut with no retries: the partial file is kept, and a second start continues it.
    QFile::remove(QDir(folder).filePath(QStringLiteral("a.gguf")));
    server.routes["/a"].cutAt = 500000;
    server.routes["/a"].cutTimes = 1;
    server.seen.clear();
    downloader.setRetries(0, 0);
    heard = download(downloader, manifest, folder);
    check(heard->failed && heard->message.contains(QLatin1String("kept")) && partialSize(QStringLiteral("a.gguf")) == 500000,
          "with no retries left the download fails, keeping what came", heard->message);
    downloader.setRetries(3, 0);
    heard = download(downloader, manifest, folder);
    check(heard->finished && has(QStringLiteral("a.gguf"), a) && noPartials() && server.seen.size() == 2
              && server.seen.at(1).range == "bytes=500000-",
          "a second start continues the partial file from its end");

    // A server that ignores ranges: the file is started over.
    QFile::remove(QDir(folder).filePath(QStringLiteral("b.gguf")));
    writeBytes(QDir(folder).filePath(EnhanceDownloader::partialName(QStringLiteral("b.gguf"))), b.left(200000));
    server.routes["/b"].ranges = false;
    server.seen.clear();
    heard = download(downloader, manifest, folder);
    check(heard->finished && has(QStringLiteral("b.gguf"), b) && server.seen.size() == 1
              && server.seen.at(0).range == "bytes=200000-",
          "a server that sends the whole file for a range: the file is started over and whole", heard->message);
    server.routes["/b"].ranges = true;

    // A partial file of the whole size is checked, with no request.
    QFile::remove(QDir(folder).filePath(QStringLiteral("c.safetensors")));
    writeBytes(QDir(folder).filePath(EnhanceDownloader::partialName(QStringLiteral("c.safetensors"))), c);
    server.seen.clear();
    heard = download(downloader, manifest, folder);
    check(heard->finished && has(QStringLiteral("c.safetensors"), c) && server.seen.isEmpty() && heard->verifying == 1,
          "a partial file with all its bytes is checked and named, with no request");

    // A redirect, followed, the range with it.
    server.routes.insert("/r", {});
    server.routes["/r"].redirectTo = "/c";
    EnhanceManifest redirected = manifest;
    redirected.files = {fileOf(QStringLiteral("vae"), QStringLiteral("c.safetensors"), server.url("/r"), c)};
    QFile::remove(QDir(folder).filePath(QStringLiteral("c.safetensors")));
    writeBytes(QDir(folder).filePath(EnhanceDownloader::partialName(QStringLiteral("c.safetensors"))), c.left(100000));
    server.seen.clear();
    heard = download(downloader, redirected, folder);
    check(heard->finished && has(QStringLiteral("c.safetensors"), c), "a redirect is followed", heard->message);
    check(server.seen.size() == 2 && server.seen.at(1).path == "/c" && server.seen.at(1).range == "bytes=100000-",
          "the range goes with the redirect",
          server.seen.size() == 2 ? QString::fromLatin1(server.seen.at(1).range) : QString::number(server.seen.size()));

    // A file that is not the one the manifest names.
    EnhanceManifest wrong = manifest;
    wrong.files = {fileOf(QStringLiteral("diffusion"), QStringLiteral("wrong.gguf"), server.url("/a"), a)};
    wrong.files[0].sha256 = sha256(b);  // the size is a's, the checksum another file's
    heard = download(downloader, wrong, folder);
    check(heard->failed && heard->message.contains(QLatin1String("checksum"))
              && !QFileInfo::exists(QDir(folder).filePath(QStringLiteral("wrong.gguf"))) && noPartials(),
          "a file whose checksum differs is deleted and the download fails, saying so", heard->message);

    // A size that differs: refused before it is downloaded.
    EnhanceManifest bigger = manifest;
    bigger.files = {fileOf(QStringLiteral("diffusion"), QStringLiteral("bigger.gguf"), server.url("/c"), a)};
    const int before = downloader.requests();
    heard = download(downloader, bigger, folder);
    check(heard->failed && heard->message.contains(QLatin1String("expected")) && downloader.requests() == before + 1
              && partialSize(QStringLiteral("bigger.gguf")) == 0,
          "a host whose file has another size fails at once, with nothing written", heard->message);
    QFile::remove(QDir(folder).filePath(EnhanceDownloader::partialName(QStringLiteral("bigger.gguf"))));

    // A 404: no retry.
    EnhanceManifest absent = manifest;
    absent.files = {fileOf(QStringLiteral("diffusion"), QStringLiteral("absent.gguf"), server.url("/nothing"), a)};
    const int before404 = downloader.requests();
    heard = download(downloader, absent, folder);
    check(heard->failed && heard->message.contains(QLatin1String("404")) && downloader.requests() == before404 + 1,
          "a 404 fails at once, naming it", heard->message);

    // A refused connection: tried again, then given up.
    EnhanceManifest refused = manifest;
    refused.files = {fileOf(QStringLiteral("diffusion"), QStringLiteral("refused.gguf"), server.closedUrl(), a)};
    const int beforeRefused = downloader.requests();
    downloader.setRetries(2, 0);
    heard = download(downloader, refused, folder);
    check(heard->failed && downloader.requests() == beforeRefused + 3,
          "a refused connection is tried again, then the download fails", heard->message);
    downloader.setRetries(3, 0);

    // A server that goes quiet.
    server.routes.insert("/quiet", {a});
    server.routes["/quiet"].stallAfter = 64 * 1024;
    EnhanceManifest quiet = manifest;
    quiet.files = {fileOf(QStringLiteral("diffusion"), QStringLiteral("quiet.gguf"), server.url("/quiet"), a)};
    downloader.setTransferTimeoutMs(700);
    downloader.setRetries(0, 0);
    heard = download(downloader, quiet, folder);
    check(heard->failed && heard->message.contains(QLatin1String("no data"))
              && partialSize(QStringLiteral("quiet.gguf")) == 64 * 1024,
          "a connection that gives no data is given up, keeping what came", heard->message);
    downloader.setTransferTimeoutMs(60000);
    downloader.setRetries(3, 0);

    // Cancel, then continue.
    QFile::remove(QDir(folder).filePath(QStringLiteral("a.gguf")));
    server.routes["/a"].chunk = 32 * 1024;
    server.routes["/a"].chunkDelayMs = 15;
    server.seen.clear();
    heard = listen(downloader);
    downloader.start(manifest, folder);
    waitFor([&] { return heard->lastDone >= 256 * 1024; }, 20000);
    downloader.cancel();
    const qint64 kept = partialSize(QStringLiteral("a.gguf"));
    settle(400);
    check(!heard->ended() && !downloader.busy() && kept >= 256 * 1024 && kept < a.size(),
          "a cancelled download says nothing more and keeps what came",
          QStringLiteral("%1 bytes kept").arg(kept));
    server.routes["/a"].chunk = 0;
    server.seen.clear();
    heard = download(downloader, manifest, folder);
    check(heard->finished && has(QStringLiteral("a.gguf"), a) && server.seen.size() == 1
              && server.seen.at(0).range == "bytes=" + QByteArray::number(kept) + "-",
          "started again, it continues from what was kept",
          server.seen.isEmpty() ? QString() : QString::fromLatin1(server.seen.at(0).range));

    // Nothing in a scripted run.
    QFile::remove(QDir(folder).filePath(QStringLiteral("a.gguf")));
    const int beforeScript = downloader.requests();
    qputenv("POSESTUDIO_IK_SCRIPT", "a script");
    heard = download(downloader, manifest, folder);
    checktool::unsetEnvironment("POSESTUDIO_IK_SCRIPT");
    check(heard->failed && downloader.requests() == beforeScript && heard->message.contains(QLatin1String("scripted")),
          "a scripted run downloads nothing", heard->message);
}

/// `--download`: one real download, printed as it goes. The exit code is 0 when it finished.
int downloadOnce(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QString manifestPath = QString::fromLocal8Bit(argv[2]);
    const QString folder = QString::fromLocal8Bit(argv[3]);
    const qint64 stopAfter = argc > 4 ? qint64(QByteArray(argv[4]).toDouble() * 1024 * 1024) : -1;
    EnhanceManifest manifest;
    QString error;
    if (!pose::readEnhanceManifest(checktool::readFile(manifestPath), manifest, &error)) {
        std::fprintf(stderr, "%s: %s\n", qPrintable(manifestPath), qPrintable(error));
        return 1;
    }
    EnhanceDownloader downloader;
    bool ended = false;
    bool ok = false;
    bool stopped = false;
    QElapsedTimer clock;
    clock.start();
    qint64 lastPrinted = -1;
    QObject::connect(&downloader, &EnhanceDownloader::progress, [&](qint64 done, qint64 total, const QString& file) {
        if (done - lastPrinted >= 16 * 1024 * 1024 || done == total) {
            std::printf("%7.1f s  %s  %.1f of %.1f MB\n", clock.elapsed() / 1000.0, qPrintable(file), done / 1048576.0,
                        total / 1048576.0);
            std::fflush(stdout);
            lastPrinted = done;
        }
        if (stopAfter >= 0 && !stopped && done >= stopAfter) {
            stopped = true;
            QTimer::singleShot(0, &downloader, [&] {
                downloader.cancel();
                std::printf("%7.1f s  stopped; starting again\n", clock.elapsed() / 1000.0);
                downloader.start(manifest, folder);
            });
        }
    });
    QObject::connect(&downloader, &EnhanceDownloader::verifying, [&](const QString& file) {
        std::printf("%7.1f s  checking %s\n", clock.elapsed() / 1000.0, qPrintable(file));
        std::fflush(stdout);
    });
    QObject::connect(&downloader, &EnhanceDownloader::finished, [&] {
        ended = true;
        ok = true;
    });
    QObject::connect(&downloader, &EnhanceDownloader::failed, [&](const QString& message) {
        ended = true;
        std::printf("failed: %s\n", qPrintable(message));
    });
    downloader.start(manifest, folder);
    while (!ended)
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 100);
    std::printf("%7.1f s  %s after %d requests\n", clock.elapsed() / 1000.0, ok ? "finished" : "ended", downloader.requests());
    return ok ? 0 : 1;
}

/// `--list`: the store over real folders, read by a real helper.
int listOnce(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    // (The models folder, read as the application reads it — the standard model at its top, the
    // user's own beside it — and any other folders after it.)
    EnhanceModelStore::Folders folders;
    folders.manifests = QStringLiteral(POSESTUDIO_ENHANCE_MODELS_SOURCE);
    folders.standard = QString::fromLocal8Bit(argv[3]);
    folders.user << folders.standard;
    for (int i = 4; i < argc; ++i)
        folders.user << QString::fromLocal8Bit(argv[i]);
    EnhanceModelStore store(folders);
    QElapsedTimer clock;
    clock.start();
    store.refresh();
    std::printf("walked %lld model files in %.2f s\n", static_cast<long long>(store.userFiles().size()),
                clock.elapsed() / 1000.0);
    for (const QString& problem : store.problems())
        std::printf("problem: %s\n", qPrintable(problem));

    EnhanceProber prober;
    prober.setProgram(QString::fromLocal8Bit(argv[2]));
    bool done = false;
    QElapsedTimer each;
    QObject::connect(&prober, &EnhanceProber::probed, [&](const QString& file, const EnhanceProbeResult& r) {
        std::printf("%6.2f s  %-48s %s\n", each.restart() / 1000.0, qPrintable(QFileInfo(file).fileName().left(48)),
                    r.ok ? qPrintable(QStringLiteral("%1%2").arg(r.family, r.complete ? QStringLiteral(", complete")
                                                                                   : QStringLiteral(", diffusion only")))
                         : qPrintable(QStringLiteral("no model: ") + r.error.left(90)));
        std::fflush(stdout);
        store.setProbeResult(file, r);
    });
    QObject::connect(&prober, &EnhanceProber::finished, [&](const QString& problem) {
        if (!problem.isEmpty())
            std::printf("prober: %s\n", qPrintable(problem));
        done = true;
    });
    clock.restart();
    each.start();
    prober.start(store.unprobedFiles());
    while (!done)
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 100);
    std::printf("read in %.1f s\n\nthe choices:\n", clock.elapsed() / 1000.0);
    for (const EnhanceModelChoice& c : store.choices()) {
        std::printf("  %-5s %-40s %-14s %s%s\n", c.ready ? "ready" : "-", qPrintable(c.name.left(40)),
                    qPrintable(c.family), qPrintable(c.recipe.recipe + QStringLiteral(" ") + QString::number(c.recipe.steps)
                                                    + QStringLiteral(" steps")),
                    c.note.isEmpty() ? "" : qPrintable(QStringLiteral(" | ") + c.note));
    }
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    if (const int code = checktool::argumentsExit(argc, argv, {{"--download", 2}, {"--list", 3}}, kUsage); code >= 0)
        return code;
    if (argc > 1 && std::string(argv[1]) == "--download")
        return downloadOnce(argc, argv);
    if (argc > 1 && std::string(argv[1]) == "--list")
        return listOnce(argc, argv);
    QCoreApplication app(argc, argv);
    for (const char* lever : kLevers)
        checktool::unsetEnvironment(lever);

    QTemporaryDir temp;
    if (!check(temp.isValid(), "a folder of the run's own"))
        return checktool::finish();
    // (Spaces and non-ASCII letters in the path, as in a user's folders.)
    const QString root = QDir(temp.path()).filePath(QStringLiteral("Models Ünïcode"));
    QDir().mkpath(root);
    note("test helper: %s", fakePath().toUtf8().constData());

    checkDescriptions();
    checkStore(QDir(root).filePath(QStringLiteral("store")));
    checkDownloader(QDir(root).filePath(QStringLiteral("download")));
    return checktool::finish();
}
