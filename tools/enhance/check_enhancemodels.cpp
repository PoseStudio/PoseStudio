// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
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
#include "civitailinks.h"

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
using pose::EnhanceLoraChoice;
using pose::EnhanceLoraFit;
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
        check(!b.hasFaceCloseup() && b.closeupFaceDenoiseFor(50) == b.closeupDenoiseFor(50),
              "close-ups with no face: no face close-up, and a face would take the close-ups' range");
        // THE FACE'S CLOSE-UP (2026-12-16): a prompt of its own and, optionally, a range of its own.
        EnhanceManifest withFace;
        QString faceError;
        const bool faceRead = pose::readEnhanceManifest(
            damaged("\"strength\": 25,", "\"strength\": 25, \"closeups\": {\"hand\": \"a hand\", \"face\": \"a face\", "
                                         "\"denoise\": [0.3, 0.5], \"faceDenoise\": [0.2, 0.4]},"),
            withFace, &faceError);
        const EnhanceRecipe& f = withFace.defaults;
        check(faceRead && f.hasFaceCloseup() && f.closeupFace == QLatin1String("a face")
                  && qAbs(f.closeupFaceDenoiseFor(50) - 0.3) < 1e-12 && qAbs(f.closeupFaceDenoiseFor(100) - 0.4) < 1e-12
                  && qAbs(f.closeupDenoiseFor(50) - 0.4) < 1e-12,
              "a face close-up read: its prompt and its own denoise range, the hands' range untouched", faceError);
        checkRefused(damaged("\"strength\": 25,", "\"strength\": 25, \"closeups\": {\"face\": \"f\", \"faceDenoise\": [0.5, 0.2]},"),
                     "a face close-up's denoise range turned round", "faceDenoise");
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

    // A LoRA's settings file (2026-12-13).
    pose::EnhanceLoraSettings loraSaid;
    check(pose::readEnhanceLoraSettings(R"({"name": " Ink ", "triggerWords": " ink style ", "weight": 70})", loraSaid,
                                        &error)
              && loraSaid.name == QLatin1String("Ink") && loraSaid.triggerWords == QLatin1String("ink style")
              && loraSaid.weight == 70,
          "a LoRA's settings are read: its name, its trigger words and its weight in percent", error);
    check(pose::readEnhanceLoraSettings("{}", loraSaid, &error) && loraSaid.name.isEmpty()
              && loraSaid.triggerWords.isEmpty() && loraSaid.weight == 100,
          "a settings file that names nothing: the file's name and the usual weight", error);
    for (const char* damaged : {R"({"weight": 151})", R"({"weight": -1})", R"({"weight": "a lot"})",
                                R"({"triggerWords": 3})", R"({"name": ["a"]})", "[1, 2]", "not json"}) {
        loraSaid = pose::EnhanceLoraSettings();
        loraSaid.name = QStringLiteral("kept");
        check(!pose::readEnhanceLoraSettings(damaged, loraSaid, &error) && loraSaid.name == QLatin1String("kept")
                  && !error.isEmpty(),
              QStringLiteral("a damaged LoRA settings file is refused, naming why, and changes nothing: %1")
                  .arg(QString::fromUtf8(damaged)),
              error);
    }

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
              && klein.defaults.denoiseFor(50) == 0.625 && klein.defaults.denoiseFor(100) == 0.875
              && klein.totalBytes() == 5125780750ll,
          // (0.625 and 0.875 EXACTLY — whole steps of its 8: the pictures Strength 50 and 100 made
          // before the schedule was begun at the share itself, 2026-12-13.)
          "the standard model: FLUX.2 klein 4B, edit, 8 steps, Strength 50 = denoise 0.625 and 100 = 0.875, 4.77 GiB",
          QStringLiteral("%1 bytes").arg(klein.totalBytes()));
    check(kleinRead && klein.defaults.hasCloseups() && klein.defaults.closeupSize == 512
              && klein.defaults.closeupDenoiseFor(50) == 0.625 && klein.defaults.negative.isEmpty()
              && klein.defaults.cfgFor(QStringLiteral("spots")) == 1.5,
          "the standard model makes close-ups (512, denoise 0.625 at Strength 50) and takes a negative prompt at cfg 1.5, "
          "with none of its own");
    check(kleinRead && klein.defaults.hasFaceCloseup()
              && qAbs(klein.defaults.closeupFaceDenoiseFor(0) - 0.4) < 1e-12
              && qAbs(klein.defaults.closeupFaceDenoiseFor(100) - 0.55) < 1e-12,
          // (Chosen on eight characters, 2026-12-16: at 0.55 the skin begins to gloss and a beard to
          // grow; under 0.4 a small face stays blurred. docs/AI_ENHANCE_PLAN.md, "The face".)
          "the standard model makes a face close-up, at denoise 0.40 to 0.55 by Strength",
          QStringLiteral("%1 to %2").arg(klein.defaults.closeupFaceDenoiseFor(0)).arg(klein.defaults.closeupFaceDenoiseFor(100)));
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
    // (The diffusion file is a small model whose layers have sizes, so a LoRA can be matched to it
    // once it is downloaded: THE LORAS.)
    QByteArray model;
    {
        const QString shapedPath = QDir(root).filePath(QStringLiteral("scratch/standard.gguf"));
        QDir().mkpath(QFileInfo(shapedPath).path());
        testmodels::writeGgufShaped(shapedPath.toStdWString(), testmodels::shapedModel(32), "flux");
        QFile shaped(shapedPath);
        if (shaped.open(QIODevice::ReadOnly))
            model = shaped.readAll();
    }
    check(model.size() > 100, "the standard model's stand-in diffusion file is made");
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
    check(!loraResult.ok && loraResult.lora && loraResult.shapes.isEmpty(),
          "a LoRA is no model: it is read as a LoRA (this one's layers have no sizes to match a model by)",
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
    check(standardChoice != nullptr && !standardChoice->ready
              && standardChoice->missingBytes == te.size() + vae.size() + model.size()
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

    // The standard model's text encoder and VAE downloaded (here: written at their size) — into
    // the folders of their roles (the layout of a ComfyUI models folder, 2026-12-13).
    const QString standardTe = QDir(standard).filePath(QStringLiteral("text_encoders/fake-te.gguf"));
    const QString standardVae = QDir(standard).filePath(QStringLiteral("vae/fake-vae.safetensors"));
    const QString standardModel = QDir(standard).filePath(QStringLiteral("diffusion_models/fake-model.gguf"));
    check(standardChoice != nullptr && PathRules::samePath(standardChoice->model.diffusion, standardModel)
              && PathRules::samePath(standardChoice->model.textEncoder, standardTe)
              && PathRules::samePath(standardChoice->model.vae, standardVae),
          "a standard model not downloaded: its files are to go into the folders of their roles",
          standardChoice != nullptr ? standardChoice->model.diffusion : QString());
    writeBytes(standardTe, te);
    writeBytes(standardVae, vae);
    writeBytes(standardModel, model.left(100));  // half done
    choices = store.choices();
    diffusionChoice = choiceOf(choices, PathRules::cleanedPath(diffusionOnly));
    standardChoice = choiceOf(choices, QStringLiteral("standard:fake-test"));
    check(diffusionChoice != nullptr && diffusionChoice->ready
              && PathRules::samePath(diffusionChoice->model.textEncoder, standardTe)
              && PathRules::samePath(diffusionChoice->model.vae, standardVae),
          "with them there, the diffusion-only file runs with the standard model's text encoder and VAE");
    check(standardChoice != nullptr && !standardChoice->ready && standardChoice->missingBytes == model.size(),
          "a standard file not at its size is not installed");
    store.refresh();
    check(store.standardFiles().isEmpty(), "… and is not read for its layers until it is whole");
    writeBytes(standardModel, model);
    choices = store.choices();
    standardChoice = choiceOf(choices, QStringLiteral("standard:fake-test"));
    check(standardChoice != nullptr && standardChoice->ready && standardChoice->missingBytes == 0
              && PathRules::samePath(standardChoice->model.diffusion, standardModel),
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
    // (The text encoder its settings name is a model file of the folder too: it is read, and is none.
    // And the standard model's diffusion file, downloaded since, is read for its layers.)
    const QString standardDiffusion = PathRules::cleanedPath(standardModel);
    check(store.standardFiles() == QStringList{standardDiffusion},
          "the standard model's diffusion file, whole, is among the files the helper reads",
          store.standardFiles().join(QStringLiteral(" | ")));
    check(store.unprobedFiles().size() == 4 && store.unprobedFiles().contains(standardDiffusion),
          "a refresh finds the new files and the downloaded standard file, and only they are to be read",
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
    // A part named on ANOTHER COMPUTER (2026-12-13) is not looked for: asking whether it is there
    // is a connection to that computer, made whenever the model list is read.
    for (const char* elsewhere : {R"({"textEncoder": "te.gguf", "vae": "//posestudio-test.invalid/share/vae.safetensors"})",
                                  R"({"textEncoder": "te.gguf", "vae": "\\\\posestudio-test.invalid\\share\\vae.safetensors"})"}) {
        writeBytes(QDir(user).filePath(QStringLiteral("own parts/Own Parts.json")), elsewhere);
        choices = store.choices();
        own = choiceOf(choices, PathRules::cleanedPath(ownParts));
        check(own != nullptr && !own->ready && own->note.contains(QLatin1String("another computer")),
              "a part its settings name on another computer is not looked for, and it says so",
              own != nullptr ? own->note : QString());
    }
    writeBytes(QDir(user).filePath(QStringLiteral("own parts/Own Parts.json")),
               R"({"textEncoder": "te.gguf", "vae": "no such vae.safetensors"})");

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
    {
        // A READING THAT NEVER ENDED (2026-12-13: the helper died over the file, or took too long)
        // is this run's word, not the file's: not asked again in this run, and not in the cache.
        EnhanceProbeResult sound;
        const bool had = store.probeResult(ownParts, sound);
        EnhanceProbeResult died;
        died.error = QStringLiteral("The AI Enhance engine stopped while reading it.");
        died.unfinished = true;
        store.setProbeResult(ownParts, died);
        check(had && store.unprobedFiles().isEmpty(), "a file the helper died over is not asked about again in this run");
        check(store.saveProbeCache(&error), "the cache is written again", error);
        EnhanceModelStore nextRun(folders);
        nextRun.refresh();
        check(nextRun.unprobedFiles() == QStringList{PathRules::cleanedPath(ownParts)},
              "… and the next run reads it again: what stopped the reading may have been the moment's",
              nextRun.unprobedFiles().join(QStringLiteral(" | ")));
        store.setProbeResult(ownParts, sound);
        store.saveProbeCache(&error);
    }
    QThread::msleep(20);
    testmodels::writeSafetensors(whole.toStdWString(), testmodels::textEncoderAlone());
    again.refresh();
    check(again.unprobedFiles() == QStringList{PathRules::cleanedPath(whole)}, "a file that changed is read again");
    EnhanceModelStore::Folders newer = folders;
    newer.probeStamp = QStringLiteral("test 2");
    EnhanceModelStore underNewer(newer);
    underNewer.refresh();
    check(underNewer.unprobedFiles().size()
                  == underNewer.userFiles().size() + underNewer.loraFiles().size() + underNewer.standardFiles().size()
              && underNewer.standardFiles().size() == 1,
          "under another PoseStudio every file is read again, the standard model's too");

    // ONE MODELS FOLDER (2026-12-12), LAID OUT AS COMFYUI'S (2026-12-13): the user's models in its
    // checkpoints and diffusion_models folders, its LoRAs in loras, the standard model's files in the
    // folders of their roles — or at its top, where PoseStudio downloaded them before the layout,
    // until they are moved into place.
    section("one folder for every model, laid out as ComfyUI's");
    const QString oneFolder = QDir(root).filePath(QStringLiteral("one folder"));
    QDir().mkpath(oneFolder);
    const auto inOne = [&](const char* path) { return QDir(oneFolder).filePath(QString::fromUtf8(path)); };
    writeBytes(inOne("fake-model.gguf"), model);              // (downloaded before the layout: at the top)
    writeBytes(inOne("clip/fake-te.gguf"), te);               // (ComfyUI's earlier name for text_encoders)
    writeBytes(inOne("vae/fake-vae.safetensors"), vae);
    // (A model of the user's under a standard file's name, in a folder of its own: the user's.)
    const QString sameName = inOne("checkpoints/mine/fake-model.gguf");
    // (THE LORAS FOLDER: `loras`; a LoRA left among the models is refused, saying where it goes.)
    const QString styleLora = inOne("loras/style.safetensors");
    const QString looseLora = inOne("checkpoints/loose lora.safetensors");
    const QString partsModel = inOne("diffusion_models/parts/Mine Too.gguf");
    const QString partsEncoder = inOne("diffusion_models/parts/encoder.safetensors");
    const QString strayVae = inOne("checkpoints/vaes/stray vae.safetensors");
    const QString unetModel = inOne("unet/In Unet.gguf");  // (ComfyUI's earlier name for diffusion_models)
    // (At the top, where the user's own models went before the layout: in no folder that is read.
    // And a text encoder of the user's in text_encoders, which is not walked: a model's part.)
    const QString atTheTop = inOne("At The Top.safetensors");
    const QString ownEncoder = inOne("text_encoders/other encoder.safetensors");
    check(testmodels::writeGguf(sameName.toStdWString(), testmodels::wholeCheckpoint(), "flux")
              && testmodels::writeSafetensors(styleLora.toStdWString(), testmodels::lora())
              && testmodels::writeSafetensors(looseLora.toStdWString(), testmodels::lora())
              && testmodels::writeSafetensors(strayVae.toStdWString(), testmodels::vaeAlone())
              && testmodels::writeGguf(partsModel.toStdWString(), testmodels::diffusionOnly(), "flux")
              && testmodels::writeGguf(unetModel.toStdWString(), testmodels::diffusionOnly(), "flux")
              && testmodels::writeSafetensors(partsEncoder.toStdWString(), testmodels::textEncoderAlone())
              && testmodels::writeSafetensors(atTheTop.toStdWString(), testmodels::wholeCheckpoint())
              && testmodels::writeSafetensors(ownEncoder.toStdWString(), testmodels::textEncoderAlone())
              && writeBytes(inOne("diffusion_models/parts/Mine Too.json"), R"({"textEncoder": "encoder.safetensors"})")
              && writeBytes(inOne("notes.txt"), "not a model"),
          "the models folder is written");
    EnhanceModelStore::Folders single = EnhanceModelStore::defaultFolders(oneFolder);
    single.manifests = manifests;
    single.probeCache.clear();
    single.probeStamp = QStringLiteral("test 1");
    EnhanceModelStore oneStore(single);
    oneStore.refresh();
    QStringList oneFound = oneStore.userFiles();
    oneFound.sort();
    QStringList oneExpected = {PathRules::cleanedPath(sameName), PathRules::cleanedPath(looseLora),
                               PathRules::cleanedPath(partsModel), PathRules::cleanedPath(partsEncoder),
                               PathRules::cleanedPath(strayVae), PathRules::cleanedPath(unetModel)};
    oneExpected.sort();
    check(oneFound == oneExpected,
          "the user's models: checkpoints, diffusion_models and unet, walked; a file under a standard file's name in "
          "a folder of the user's is the user's; the top and text_encoders are not walked",
          oneFound.join(QStringLiteral(" | ")));
    check(oneStore.strayFiles() == QStringList{PathRules::cleanedPath(atTheTop)},
          "a model file at the folder's top is in no folder that is read, and is said — not the standard model's file "
          "there, nor a file that is no model",
          oneStore.strayFiles().join(QStringLiteral(" | ")));
    check(!oneStore.unprobedFiles().contains(PathRules::cleanedPath(atTheTop)), "… and it is never read");
    const Probes oneHeard = probe(oneStore.unprobedFiles());
    for (auto it = oneHeard.byFile.constBegin(); it != oneHeard.byFile.constEnd(); ++it)
        oneStore.setProbeResult(it.key(), it.value());
    QVector<EnhanceModelChoice> oneChoices = oneStore.choices();
    const EnhanceModelChoice* oneStandard = choiceOf(oneChoices, QStringLiteral("standard:fake-test"));
    check(oneStandard != nullptr && oneStandard->ready && PathRules::samePath(oneStandard->model.diffusion, inOne("fake-model.gguf"))
              && PathRules::samePath(oneStandard->model.textEncoder, inOne("clip/fake-te.gguf"))
              && PathRules::samePath(oneStandard->model.vae, inOne("vae/fake-vae.safetensors")),
          "the standard model is installed from where its files are: the top (as downloaded before the layout), clip "
          "and vae");

    // Moved into place: the file at the top goes into diffusion_models; clip is left as it is.
    QStringList moved;
    QStringList notMoved;
    check(oneStore.moveStandardFilesIntoPlace(&moved, &notMoved) == 1
              && moved == QStringList{PathRules::cleanedPath(inOne("diffusion_models/fake-model.gguf"))}
              && notMoved.isEmpty() && !QFileInfo::exists(inOne("fake-model.gguf"))
              && QFileInfo(inOne("diffusion_models/fake-model.gguf")).size() == model.size(),
          "the standard model's file at the folder's top is moved into the folder of its role (only that one)",
          moved.join(QStringLiteral(" | ")) + notMoved.join(QStringLiteral(" | ")));
    check(oneStore.moveStandardFilesIntoPlace() == 0, "… once");
    oneStore.refresh();
    oneChoices = oneStore.choices();
    oneStandard = choiceOf(oneChoices, QStringLiteral("standard:fake-test"));
    check(oneStandard != nullptr && oneStandard->ready
              && PathRules::samePath(oneStandard->model.diffusion, inOne("diffusion_models/fake-model.gguf"))
              && !oneStore.userFiles().contains(PathRules::cleanedPath(inOne("diffusion_models/fake-model.gguf"))),
          "the standard model runs from it there, and diffusion_models' walk takes it for the standard file, not the "
          "user's");
    writeBytes(inOne("fake-model.gguf"), model);
    check(oneStore.moveStandardFilesIntoPlace() == 0 && QFileInfo::exists(inOne("fake-model.gguf")),
          "a second copy at the top is not moved over the file in place");
    QFile::remove(inOne("fake-model.gguf"));
    writeBytes(inOne("fake-model.gguf"), model.left(10));
    oneStore.refresh();
    check(oneStore.moveStandardFilesIntoPlace() == 0
              && [&] {
                     const QVector<EnhanceModelChoice> now = oneStore.choices();
                     const EnhanceModelChoice* c = choiceOf(now, QStringLiteral("standard:fake-test"));
                     return c != nullptr && PathRules::samePath(c->model.diffusion, inOne("diffusion_models/fake-model.gguf"));
                 }(),
          "a file of that name at the top not at its size is left there, and the whole one in place is used");
    QFile::remove(inOne("fake-model.gguf"));
    oneStore.refresh();
    check(oneChoices.size() == 4 && choiceOf(oneChoices, PathRules::cleanedPath(sameName)) != nullptr
              && choiceOf(oneChoices, PathRules::cleanedPath(partsModel)) != nullptr
              && choiceOf(oneChoices, PathRules::cleanedPath(unetModel)) != nullptr,
          "the list: the standard model and the user's three models, once each", QString::number(oneChoices.size()));
    check(oneStore.loraFiles() == QStringList{PathRules::cleanedPath(styleLora)},
          "the loras folder is walked apart: its file is no file of the models'", oneStore.loraFiles().join(QStringLiteral(" | ")));
    const QVector<EnhanceRefusedFile> refused = oneStore.refusedFiles();
    QStringList refusedText;
    for (const EnhanceRefusedFile& r : refused)
        refusedText << QFileInfo(r.path).fileName() + QStringLiteral(": ") + r.reason;
    const auto refusedFor = [&](const QString& path) -> QString {
        for (const EnhanceRefusedFile& r : refused) {
            if (PathRules::samePath(r.path, path))
                return r.reason;
        }
        return QString();
    };
    check(refused.size() == 2 && refusedFor(strayVae).contains(QLatin1String("VAE"))
              && refusedFor(looseLora).contains(QLatin1String("loras folder")),
          "the files that are no models: the VAE alone, and the LoRA left among the models, each with its reason — "
          "not the text encoder a model's settings name",
          refusedText.join(QStringLiteral(" | ")));
    const QVector<EnhanceLoraChoice> oneLoras = oneStore.loras();
    check(oneLoras.size() == 1 && PathRules::samePath(oneLoras.front().key, styleLora)
              && oneLoras.front().name == QLatin1String("style") && oneLoras.front().weight == 100,
          "the LoRA is listed as one, under its file's name, at the usual weight");

    // The default folders.
    const QString myModels = QDir(root).filePath(QStringLiteral("My Models"));
    const EnhanceModelStore::Folders defaults = EnhanceModelStore::defaultFolders(
        myModels, {QDir(root).filePath(QStringLiteral("other")), myModels + QStringLiteral("/"), QString()});
    const QDir my(myModels);
    check(defaults.user.size() == 4 && PathRules::samePath(defaults.standard, myModels)
              && PathRules::samePath(defaults.loras, my.filePath(QStringLiteral("loras")))
              && PathRules::samePath(defaults.user.at(0), my.filePath(QStringLiteral("checkpoints")))
              && PathRules::samePath(defaults.user.at(1), my.filePath(QStringLiteral("diffusion_models")))
              && PathRules::samePath(defaults.user.at(2), my.filePath(QStringLiteral("unet")))
              && defaults.user.at(3).endsWith(QLatin1String("other"))
              && defaults.manifests.endsWith(QLatin1String("engines/enhance/models")),
          "the default folders: the models folder named is the standard folder; its checkpoints, diffusion_models and "
          "unet the user's, the others after them without repeats; its loras the LoRAs'",
          defaults.user.join(QStringLiteral(" | ")));
    const EnhanceModelStore::Folders unnamed = EnhanceModelStore::defaultFolders(QString());
    check(PathRules::samePath(unnamed.standard, EnhanceModelStore::defaultModelsFolder())
              && unnamed.standard.endsWith(QLatin1String("AI Models")) && unnamed.user.size() == 3
              && unnamed.user.front().endsWith(QLatin1String("AI Models/checkpoints")),
          "with none named, the default models folder, and its folders alone", unnamed.user.join(QStringLiteral(" | ")));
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
    check(rough.byFile.value(crashFile).unfinished && rough.byFile.value(hangFile).unfinished
              && !rough.byFile.value(diffusionOnly).unfinished,
          "both are readings that never ended (kept for this run only); a file that was read is not");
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

// ---- the LoRAs ---------------------------------------------------------------------------------------

/// THE CIVITAI PAGES (2026-12-14, civitailinks.h): the checkpoints AI Enhance can run, and the
/// LoRAs made for the model chosen — which base models a family and a model's names say, every
/// one a name Civitai has, and the pages written as the site writes them in a browser's address bar.
void checkCivitaiLinks()
{
    section("the Civitai pages");
    // Civitai's base models of its API's enums (2026-12-14), as far as a mapping may name them.
    const QStringList known{
        QStringLiteral("SD 1.5"), QStringLiteral("SD 2.0"), QStringLiteral("SD 2.0 768"), QStringLiteral("SD 2.1"),
        QStringLiteral("SD 2.1 768"), QStringLiteral("SDXL 1.0"), QStringLiteral("Pony"),
        QStringLiteral("Illustrious"), QStringLiteral("NoobAI"), QStringLiteral("SD 3"), QStringLiteral("SD 3.5"),
        QStringLiteral("SD 3.5 Large"), QStringLiteral("SD 3.5 Medium"), QStringLiteral("Flux.1 S"),
        QStringLiteral("Flux.1 D"), QStringLiteral("Flux.1 Krea"), QStringLiteral("Flux.2 D"),
        QStringLiteral("Flux.2 Klein 9B"), QStringLiteral("Flux.2 Klein 9B-base"), QStringLiteral("Flux.2 Klein 4B"),
        QStringLiteral("Flux.2 Klein 4B-base"), QStringLiteral("Chroma"), QStringLiteral("ZImageTurbo"),
        QStringLiteral("ZImageBase"), QStringLiteral("Qwen"), QStringLiteral("Qwen 2.1")};

    check(civitai::modelsPage().toString(QUrl::FullyEncoded)
              == QStringLiteral("https://civitai.com/models?sort=Most+Downloaded&types=Checkpoint&baseModels=SD+1.5"
                                "&baseModels=SDXL+1.0&baseModels=Pony&baseModels=Illustrious"
                                "&baseModels=Flux.2+Klein+4B&fileFormats=SafeTensor&fileFormats=GGUF"),
          "the models page: SD 1.5, SDXL 1.0, Pony, Illustrious and klein 4B checkpoints, .safetensors or .gguf, "
          "the most downloaded first, as the site writes it");

    const auto bases = [](const char* family, const QStringList& names) {
        return civitai::loraBaseModelsFor(QString::fromLatin1(family), names);
    };
    check(bases("Flux.2 klein", {QStringLiteral("FLUX.2 klein 4B"), QStringLiteral("flux2-klein-4b")})
              == QStringList({QStringLiteral("Flux.2 Klein 4B"), QStringLiteral("Flux.2 Klein 4B-base")}),
          "the standard model: klein 4B's LoRAs, those trained on its base model too");
    check(bases("Flux.2 klein", {QStringLiteral("my klein"), QStringLiteral("flux-2-klein-9b-Q8_0")})
              == QStringList({QStringLiteral("Flux.2 Klein 9B"), QStringLiteral("Flux.2 Klein 9B-base")}),
          "a klein model whose file says 9B: klein 9B's");
    check(bases("Flux.2 klein", {QStringLiteral("klein-tune-v19b")}).first() == QStringLiteral("Flux.2 Klein 4B"),
          "\"19b\" is no 9B");
    check(bases("SDXL", {QStringLiteral("ponyRealism_v22MainVAE")}) == QStringList({QStringLiteral("Pony")}),
          "an SDXL checkpoint named for Pony: Pony's");
    check(bases("SDXL", {QStringLiteral("WAI-illustrious-SDXL")})
              == QStringList({QStringLiteral("Illustrious"), QStringLiteral("NoobAI")}),
          "one named for Illustrious: Illustrious's and NoobAI's");
    check(bases("SDXL", {QStringLiteral("noobaiXLNAIXL_vPred10")}).first() == QStringLiteral("Illustrious"),
          "one named for NoobAI: the same");
    check(bases("SDXL", {QStringLiteral("sd_xl_base_1.0"), QStringLiteral("juggernautXL")})
              == QStringList({QStringLiteral("SDXL 1.0")}),
          "an SDXL checkpoint its name says nothing more of: SDXL 1.0's");
    check(bases("SD 1.x", {QStringLiteral("hyperRealism_30")}) == QStringList({QStringLiteral("SD 1.5")}),
          "an SD 1.x checkpoint: SD 1.5's");
    check(bases("Flux", {QStringLiteral("flux1-dev-fp8")}) == QStringList({QStringLiteral("Flux.1 D")}),
          "a FLUX.1 checkpoint: FLUX.1 dev's");
    check(bases("Flux", {QStringLiteral("flux1-schnell")}) == QStringList({QStringLiteral("Flux.1 S")}),
          "a FLUX.1 schnell checkpoint: schnell's");
    check(bases("Flux", {QStringLiteral("flux1-krea-dev_fp8")}).first() == QStringLiteral("Flux.1 Krea"),
          "a FLUX.1 Krea checkpoint: Krea's first");
    check(bases("Wan 2.x", {QStringLiteral("wan2.2_t2v")}).isEmpty() && bases("", {}).isEmpty()
              && bases("SDXL (SSD1B)", {QStringLiteral("ssd-1b")}).isEmpty(),
          "a video model, no family, a distilled SDXL: none");

    bool allKnown = true;
    for (const char* family : {"SD 1.x", "SD 1.x Inpaint", "SD 2.x", "SDXL", "SDXL Inpaint", "SD3.x", "Flux",
                               "Flux.2 klein", "Flux.2", "Chroma", "Z-Image", "Qwen Image", "Qwen Image 2.1"}) {
        for (const QStringList& names : {QStringList(), QStringList({QStringLiteral("pony")}),
                                         QStringList({QStringLiteral("illustrious medium schnell")}),
                                         QStringList({QStringLiteral("krea large 9b")})}) {
            const QStringList got = bases(family, names);
            if (got.isEmpty()) {
                note("no base model for %s", family);
                allKnown = false;
            }
            for (const QString& base : got) {
                if (!known.contains(base)) {
                    note("%s: \"%s\" is no base model of Civitai's", family, base.toUtf8().constData());
                    allKnown = false;
                }
            }
        }
    }
    check(allKnown, "every family AI Enhance may run has base models, every one a name Civitai has");

    check(civitai::lorasPage({QStringLiteral("Flux.2 Klein 4B")}).toString(QUrl::FullyEncoded)
              == QStringLiteral("https://civitai.com/search/models?baseModel=Flux.2%20Klein%204B&modelType=LORA"
                                "&modelType=LoCon&sortBy=models_v9%3Ametrics.downloadCount%3Adesc"),
          "the LoRAs page: Civitai's search, LoRAs and LoCons, the most downloaded first, as the site writes it");
    check(civitai::lorasPage({QStringLiteral("Illustrious"), QStringLiteral("NoobAI")}).toString(QUrl::FullyEncoded)
              == QStringLiteral("https://civitai.com/search/models?baseModel=Illustrious&baseModel=NoobAI"
                                "&modelType=LORA&modelType=LoCon&sortBy=models_v9%3Ametrics.downloadCount%3Adesc"),
          "two base models: the key repeated");
    check(civitai::lorasPage({}).isEmpty(), "no base model: no page");
}

/// THE LORAS (2026-12-13): the LoRAs of the models folder, their settings files, and which model
/// each fits, read from the sizes of their layers — the standard model's diffusion file read for its
/// own once it is downloaded.
void checkLoras(const QString& root)
{
    section("the LoRAs, and which model each fits");
    const QString manifests = QDir(root).filePath(QStringLiteral("descriptions"));
    const QString models = QDir(root).filePath(QStringLiteral("AI Models"));
    const QString cache = QDir(root).filePath(QStringLiteral("state/probes.json"));
    QDir().mkpath(models);

    // The standard model: a diffusion file of width 32, its parts, each in the folder of its role.
    const QString standardDiffusion = QDir(models).filePath(QStringLiteral("diffusion_models/fake-model.gguf"));
    QDir().mkpath(QFileInfo(standardDiffusion).path());
    testmodels::writeGgufShaped(standardDiffusion.toStdWString(), testmodels::shapedModel(32), "flux");
    const QByteArray model = checktool::readFile(standardDiffusion);
    const QByteArray te(300, 't');
    const QByteArray vae(200, 'v');
    writeBytes(QDir(models).filePath(QStringLiteral("text_encoders/fake-te.gguf")), te);
    writeBytes(QDir(models).filePath(QStringLiteral("vae/fake-vae.safetensors")), vae);
    writeBytes(QDir(manifests).filePath(QStringLiteral("fake-test.json")),
               QStringLiteral(R"({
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
                   .arg(sha256(vae)).arg(vae.size())
                   .toUtf8());
    writeBytes(QDir(manifests).filePath(QStringLiteral("families.json")), R"({
      "format": "posestudio.enhance-families", "version": 1, "families": {},
      "default": {"recipe": "img2img", "steps": 20}
    })");

    // The user's: a model of width 48, and five LoRAs.
    const QString ownModel = QDir(models).filePath(QStringLiteral("diffusion_models/mine/Own Model.gguf"));
    const QString fits = QDir(models).filePath(QStringLiteral("loras/fits.safetensors"));
    const QString other = QDir(models).filePath(QStringLiteral("loras/other.safetensors"));
    const QString half = QDir(models).filePath(QStringLiteral("loras/half.safetensors"));
    const QString plain = QDir(models).filePath(QStringLiteral("loras/plain.safetensors"));
    const QString broken = QDir(models).filePath(QStringLiteral("loras/broken.safetensors"));
    QDir().mkpath(QFileInfo(ownModel).path());
    QDir().mkpath(QFileInfo(fits).path());
    std::vector<testmodels::Shaped> halfTensors = testmodels::shapedLora(32);
    {
        // One kind of layer more, of a size the model of width 32 does not have: 3 of 4 kinds fit.
        halfTensors.push_back({"lora_unet_double_blocks_1_img_attn_qkv.lora_down.weight", {4, 40}});
        halfTensors.push_back({"lora_unet_double_blocks_1_img_attn_qkv.lora_up.weight", {120, 4}});
    }
    check(testmodels::writeGgufShaped(ownModel.toStdWString(), testmodels::shapedModel(48), "flux")
              && testmodels::writeSafetensorsShaped(fits.toStdWString(), testmodels::shapedLora(32))
              && testmodels::writeSafetensorsShaped(other.toStdWString(), testmodels::shapedLora(48))
              && testmodels::writeSafetensorsShaped(half.toStdWString(), halfTensors)
              && testmodels::writeSafetensors(plain.toStdWString(), testmodels::lora())
              && testmodels::writeSafetensors(broken.toStdWString(), testmodels::lora())
              && writeBytes(QDir(models).filePath(QStringLiteral("loras/fits.json")),
                            R"({"name": "Ink Lines", "triggerWords": "ink style", "weight": 80})")
              && writeBytes(QDir(models).filePath(QStringLiteral("loras/broken.json")), R"({"weight": "a lot"})"),
          "the models folder is written");

    // (And what does not belong: a model in the LoRAs folder, a LoRA left among the models.)
    const QString modelAmongLoras = QDir(models).filePath(QStringLiteral("loras/a model.gguf"));
    const QString loraAmongModels = QDir(models).filePath(QStringLiteral("checkpoints/stray lora.safetensors"));
    QDir().mkpath(QFileInfo(loraAmongModels).path());
    check(testmodels::writeGgufShaped(modelAmongLoras.toStdWString(), testmodels::shapedModel(16), "flux")
              && testmodels::writeSafetensorsShaped(loraAmongModels.toStdWString(), testmodels::shapedLora(32)),
          "a model put among the LoRAs, and a LoRA among the models");

    EnhanceModelStore::Folders folders = EnhanceModelStore::defaultFolders(models);
    folders.manifests = manifests;
    folders.probeCache = cache;
    folders.probeStamp = QStringLiteral("test 1");
    EnhanceModelStore store(folders);
    store.refresh();
    check(store.loraFiles().size() == 6 && !store.userFiles().contains(PathRules::cleanedPath(fits))
              && store.userFiles().contains(PathRules::cleanedPath(loraAmongModels)),
          "the loras folder's files are its own, the model folders' the models'",
          store.loraFiles().join(QStringLiteral(" | ")));
    check(store.standardFiles() == QStringList{PathRules::cleanedPath(standardDiffusion)},
          "the standard model's diffusion file, downloaded, is to be read for its layers",
          store.standardFiles().join(QStringLiteral(" | ")));
    check(store.unprobedFiles().contains(PathRules::cleanedPath(standardDiffusion))
              && !store.userFiles().contains(PathRules::cleanedPath(standardDiffusion)),
          "… with the user's files, though it is no file of theirs");
    check(store.loras().isEmpty(), "before the helper has read anything, there is no LoRA to list");

    const Probes heard = probe(store.unprobedFiles());
    for (auto it = heard.byFile.constBegin(); it != heard.byFile.constEnd(); ++it)
        store.setProbeResult(it.key(), it.value());
    check(heard.finished && store.unprobedFiles().isEmpty(), "everything is read", heard.problem);
    EnhanceProbeResult standardRead;
    check(store.probeResult(standardDiffusion, standardRead) && standardRead.ok && standardRead.shapes.size() == 3,
          "the standard model's layers: three sizes", QString::number(standardRead.shapes.size()));

    const QVector<EnhanceLoraChoice> loras = store.loras();
    auto loraOf = [&](const QString& path) -> const EnhanceLoraChoice* {
        for (const EnhanceLoraChoice& l : loras) {
            if (PathRules::samePath(l.key, path))
                return &l;
        }
        return nullptr;
    };
    check(loras.size() == 5, "every LoRA of the loras folder is listed, and nothing else", QString::number(loras.size()));
    {
        const QVector<EnhanceRefusedFile> notLoras = store.refusedLoraFiles();
        check(notLoras.size() == 1 && PathRules::samePath(notLoras.front().path, modelAmongLoras)
                  && notLoras.front().reason.contains(QLatin1String("not a LoRA"))
                  && notLoras.front().reason.contains(QLatin1String("checkpoints")),
              "a model in the loras folder is no LoRA, and says where it goes",
              notLoras.isEmpty() ? QString() : notLoras.front().reason);
        bool strayRefused = false;
        for (const EnhanceRefusedFile& r : store.refusedFiles())
            strayRefused = strayRefused || (PathRules::samePath(r.path, loraAmongModels) && r.reason.contains(QLatin1String("loras folder")));
        check(strayRefused, "a LoRA among the models is no model, and says where it goes");
    }
    const EnhanceLoraChoice* fitsLora = loraOf(fits);
    const EnhanceLoraChoice* otherLora = loraOf(other);
    const EnhanceLoraChoice* halfLora = loraOf(half);
    const EnhanceLoraChoice* plainLora = loraOf(plain);
    const EnhanceLoraChoice* brokenLora = loraOf(broken);
    check(fitsLora != nullptr && fitsLora->name == QLatin1String("Ink Lines")
              && fitsLora->triggerWords == QLatin1String("ink style") && fitsLora->weight == 80 && fitsLora->note.isEmpty(),
          "a LoRA with a settings file: its name, trigger words and weight from it");
    check(plainLora != nullptr && plainLora->name == QLatin1String("plain") && plainLora->weight == 100
              && plainLora->triggerWords.isEmpty() && plainLora->shapes.isEmpty(),
          "a LoRA without one: its file's name at the usual weight");
    check(brokenLora != nullptr && brokenLora->name == QLatin1String("broken") && brokenLora->weight == 100
              && brokenLora->note.contains(QLatin1String("broken.json")),
          "a LoRA whose settings file cannot be read: listed all the same, saying why",
          brokenLora != nullptr ? brokenLora->note : QString());

    const QVector<EnhanceModelChoice> choices = store.choices();
    const EnhanceModelChoice* standardChoice = choiceOf(choices, QStringLiteral("standard:fake-test"));
    const EnhanceModelChoice* ownChoice = choiceOf(choices, PathRules::cleanedPath(ownModel));
    check(standardChoice != nullptr && standardChoice->ready && ownChoice != nullptr,
          "the standard model and the user's model are listed");
    if (fitsLora == nullptr || otherLora == nullptr || halfLora == nullptr || plainLora == nullptr
        || standardChoice == nullptr || ownChoice == nullptr)
        return;
    using Verdict = EnhanceLoraFit::Verdict;
    check(store.loraFit(*fitsLora, *standardChoice).verdict == Verdict::Fits
              && store.loraFit(*fitsLora, *standardChoice).note.isEmpty(),
          "a LoRA made for the standard model fits it");
    const EnhanceLoraFit otherFit = store.loraFit(*otherLora, *standardChoice);
    check(otherFit.verdict == Verdict::DoesNotFit && !otherFit.usable()
              && otherFit.note.contains(QLatin1String("none of the layers")),
          "a LoRA made for another model does not fit it, and says so", otherFit.note);
    check(store.loraFit(*otherLora, *ownChoice).verdict == Verdict::Fits
              && store.loraFit(*fitsLora, *ownChoice).verdict == Verdict::DoesNotFit,
          "… and it fits the model it was made for, which the first does not");
    const EnhanceLoraFit halfFit = store.loraFit(*halfLora, *standardChoice);
    check(halfFit.verdict == Verdict::DoesNotFit && halfFit.note.contains(QLatin1String("1 of the 4")),
          "a LoRA three quarters of whose layers fit is for another model (under the 90 % asked)", halfFit.note);
    const EnhanceLoraFit plainFit = store.loraFit(*plainLora, *standardChoice);
    check(plainFit.verdict == Verdict::Unknown && plainFit.usable() && !plainFit.note.isEmpty(),
          "a LoRA whose layers have no sizes to read: not known, and usable", plainFit.note);

    // A model the helper has not read: not known.
    {
        EnhanceModelStore fresh(folders);
        fresh.refresh();  // (no cache yet: nothing read)
        const QVector<EnhanceModelChoice> freshChoices = fresh.choices();
        const EnhanceModelChoice* freshStandard = choiceOf(freshChoices, QStringLiteral("standard:fake-test"));
        const EnhanceLoraFit unread = freshStandard != nullptr ? fresh.loraFit(*fitsLora, *freshStandard) : EnhanceLoraFit();
        check(freshStandard != nullptr && unread.verdict == Verdict::Unknown && unread.usable()
                  && unread.note.contains(QLatin1String("not been read")),
              "a model the helper has not read yet: whether a LoRA fits it is not known", unread.note);
    }

    // The cache keeps what a LoRA is and the layers' sizes; one of the earlier version is read again.
    QString error;
    check(store.saveProbeCache(&error), "the cache is written", error);
    EnhanceModelStore again(folders);
    again.refresh();
    const QVector<EnhanceLoraChoice> againLoras = again.loras();
    const QVector<EnhanceModelChoice> againChoices = again.choices();
    const EnhanceModelChoice* againStandard = choiceOf(againChoices, QStringLiteral("standard:fake-test"));
    const EnhanceLoraChoice* againFits = nullptr;
    for (const EnhanceLoraChoice& l : againLoras) {
        if (PathRules::samePath(l.key, fits))
            againFits = &l;
    }
    check(again.unprobedFiles().isEmpty() && againLoras.size() == 5 && againFits != nullptr && againStandard != nullptr
              && againFits->shapes == fitsLora->shapes
              && again.loraFit(*againFits, *againStandard).verdict == Verdict::Fits,
          "a new store reads it: the LoRAs and their layers' sizes, the standard model's too, nothing to read again");
    QByteArray cached = checktool::readFile(cache);
    const QByteArray versionTwo = "\"version\": 2";
    const bool hadVersion = cached.contains(versionTwo);
    cached.replace(versionTwo, "\"version\": 1");
    writeBytes(cache, cached);
    EnhanceModelStore older(folders);
    older.refresh();
    check(hadVersion
              && older.unprobedFiles().size()
                     == older.userFiles().size() + older.loraFiles().size() + older.standardFiles().size()
              && older.loras().isEmpty(),
          "a cache of the version before (it had no LoRAs and no sizes) is read again from the files");
}

// ---- the downloader ---------------------------------------------------------------------------------

/// A small HTTP/1.1 server: one response a connection, ranges, redirects, cut and slow bodies.
class TestServer {
public:
    struct Route {
        QByteArray body;
        bool ranges = true;
        int status = 200;           ///< another status: sent with no body
        int statusTimes = 0;        ///< ...in this many responses only (0: in every one), then the body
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
            const int said = route.status;
            if (route.statusTimes > 0 && --route.statusTimes == 0)
                route.status = 200; // (the last of its times: the body from the next response on)
            sendHead(socket, QByteArray::number(said) + " Status", {"Content-Length: 0"});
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
    // (Each file goes into the models folder's folder of its role — enhancemodels.h's layout, a
    // ComfyUI models folder's: the encoder b into text_encoders, the VAE c into vae, the rest, the
    // diffusion files, into diffusion_models.)
    auto inFolder = [&](const QString& name) {
        const char* role = name == QLatin1String("b.gguf")          ? "text_encoders"
                           : name == QLatin1String("c.safetensors") ? "vae"
                                                                    : "diffusion_models";
        return QDir(QDir(folder).filePath(QLatin1String(role))).filePath(name);
    };
    auto partialOf = [&](const QString& name) {
        return QDir(QFileInfo(inFolder(name)).path()).filePath(EnhanceDownloader::partialName(name));
    };
    auto has = [&](const QString& name, const QByteArray& bytes) {
        return checktool::readFile(inFolder(name)) == bytes;
    };
    auto partialSize = [&](const QString& name) {
        return QFileInfo(partialOf(name)).size();
    };
    auto noPartials = [&] {
        for (const char* role : {"diffusion_models", "text_encoders", "vae", ""}) {
            if (!QDir(QDir(folder).filePath(QLatin1String(role))).entryList({QStringLiteral("*.partial")}, QDir::Files).isEmpty())
                return false;
        }
        return true;
    };

    EnhanceDownloader downloader;
    downloader.setRetries(3, 0);

    // A fresh download.
    auto heard = download(downloader, manifest, folder);
    check(heard->finished && !heard->failed, "a fresh download finishes", heard->message);
    check(has(QStringLiteral("a.gguf"), a) && has(QStringLiteral("b.gguf"), b) && has(QStringLiteral("c.safetensors"), c)
              && noPartials(),
          "every file is there, byte for byte, under its name in the folder of its role, and no partial file is left");
    check(heard->verifying == 3 && heard->lastDone == heard->lastTotal && heard->lastTotal == a.size() + b.size() + c.size()
              && !heard->backwards,
          "each file is checked; the progress ends at the whole, never going back");
    check(downloader.requests() == 3 && !downloader.busy(), "one request a file");

    // Files there already.
    heard = download(downloader, manifest, folder);
    check(heard->finished && downloader.requests() == 3 && heard->verifying == 0,
          "files there already are neither fetched nor read again");

    // A connection cut, continued by a retry.
    QFile::remove(inFolder(QStringLiteral("a.gguf")));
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
    QFile::remove(inFolder(QStringLiteral("a.gguf")));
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
    QFile::remove(inFolder(QStringLiteral("b.gguf")));
    writeBytes(partialOf(QStringLiteral("b.gguf")), b.left(200000));
    server.routes["/b"].ranges = false;
    server.seen.clear();
    heard = download(downloader, manifest, folder);
    check(heard->finished && has(QStringLiteral("b.gguf"), b) && server.seen.size() == 1
              && server.seen.at(0).range == "bytes=200000-",
          "a server that sends the whole file for a range: the file is started over and whole", heard->message);
    server.routes["/b"].ranges = true;

    // A partial file of the whole size is checked, with no request.
    QFile::remove(inFolder(QStringLiteral("c.safetensors")));
    writeBytes(partialOf(QStringLiteral("c.safetensors")), c);
    server.seen.clear();
    heard = download(downloader, manifest, folder);
    check(heard->finished && has(QStringLiteral("c.safetensors"), c) && server.seen.isEmpty() && heard->verifying == 1,
          "a partial file with all its bytes is checked and named, with no request");

    // A redirect, followed, the range with it.
    server.routes.insert("/r", {});
    server.routes["/r"].redirectTo = "/c";
    EnhanceManifest redirected = manifest;
    redirected.files = {fileOf(QStringLiteral("vae"), QStringLiteral("c.safetensors"), server.url("/r"), c)};
    QFile::remove(inFolder(QStringLiteral("c.safetensors")));
    writeBytes(partialOf(QStringLiteral("c.safetensors")), c.left(100000));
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
              && !QFileInfo::exists(inFolder(QStringLiteral("wrong.gguf"))) && noPartials(),
          "a file whose checksum differs is deleted and the download fails, saying so", heard->message);

    // A size that differs: refused before it is downloaded.
    EnhanceManifest bigger = manifest;
    bigger.files = {fileOf(QStringLiteral("diffusion"), QStringLiteral("bigger.gguf"), server.url("/c"), a)};
    const int before = downloader.requests();
    heard = download(downloader, bigger, folder);
    check(heard->failed && heard->message.contains(QLatin1String("expected")) && downloader.requests() == before + 1
              && partialSize(QStringLiteral("bigger.gguf")) == 0,
          "a host whose file has another size fails at once, with nothing written", heard->message);
    QFile::remove(partialOf(QStringLiteral("bigger.gguf")));

    // A 404: no retry.
    EnhanceManifest absent = manifest;
    absent.files = {fileOf(QStringLiteral("diffusion"), QStringLiteral("absent.gguf"), server.url("/nothing"), a)};
    const int before404 = downloader.requests();
    heard = download(downloader, absent, folder);
    check(heard->failed && heard->message.contains(QLatin1String("404")) && downloader.requests() == before404 + 1,
          "a 404 fails at once, naming it", heard->message);

    // A 429 or a 408 is the host's own "ask again" (2026-12-13): tried again, like a dropped
    // connection — it was an answer the download failed on at once.
    QFile::remove(inFolder(QStringLiteral("busy.gguf")));
    server.routes["/busy"].body = a;
    server.routes["/busy"].status = 429;
    server.routes["/busy"].statusTimes = 2;
    EnhanceManifest busyHost = manifest;
    busyHost.files = {fileOf(QStringLiteral("diffusion"), QStringLiteral("busy.gguf"), server.url("/busy"), a)};
    const int beforeBusy = downloader.requests();
    downloader.setRetries(3, 0);
    heard = download(downloader, busyHost, folder);
    check(heard->finished && has(QStringLiteral("busy.gguf"), a) && downloader.requests() == beforeBusy + 3,
          "a host that answers 429 twice and then sends the file: tried again, and downloaded", heard->message);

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
    QFile::remove(inFolder(QStringLiteral("a.gguf")));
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
    QFile::remove(inFolder(QStringLiteral("a.gguf")));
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
    // (The models folder, read as the application reads it — laid out as a ComfyUI models folder
    // is — and any other folders after it, walked whole.)
    QStringList extra;
    for (int i = 4; i < argc; ++i)
        extra << QString::fromLocal8Bit(argv[i]);
    EnhanceModelStore::Folders folders = EnhanceModelStore::defaultFolders(QString::fromLocal8Bit(argv[3]), extra);
    // (POSESTUDIO_ENHANCE_MANIFESTS names other descriptions: the stand-ins', say. And no cache:
    // this reads everything, and writes nothing.)
    folders.manifests = qEnvironmentVariable("POSESTUDIO_ENHANCE_MANIFESTS", QStringLiteral(POSESTUDIO_ENHANCE_MODELS_SOURCE));
    folders.probeCache.clear();
    EnhanceModelStore store(folders);
    QElapsedTimer clock;
    clock.start();
    store.refresh();
    std::printf("walked %lld model files in %.2f s\n", static_cast<long long>(store.userFiles().size()),
                clock.elapsed() / 1000.0);
    for (const QString& problem : store.problems())
        std::printf("problem: %s\n", qPrintable(problem));
    for (const QString& stray : store.strayFiles())
        std::printf("at the top, in no model folder: %s\n", qPrintable(QFileInfo(stray).fileName()));

    EnhanceProber prober;
    prober.setProgram(QString::fromLocal8Bit(argv[2]));
    bool done = false;
    QElapsedTimer each;
    QObject::connect(&prober, &EnhanceProber::probed, [&](const QString& file, const EnhanceProbeResult& r) {
        const QString what =
            r.lora ? QStringLiteral("LoRA, %1 kinds of layer").arg(r.shapes.size())
            : r.ok ? QStringLiteral("%1%2, %3 kinds of layer")
                         .arg(r.family, r.complete ? QStringLiteral(", complete") : QStringLiteral(", diffusion only"))
                         .arg(r.shapes.size())
                   : QStringLiteral("no model: ") + r.error.left(90);
        std::printf("%6.2f s  %-48s %s\n", each.restart() / 1000.0, qPrintable(QFileInfo(file).fileName().left(48)),
                    qPrintable(what));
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
    // The LoRAs, and which of the models each fits (THE LORAS).
    const QVector<EnhanceLoraChoice> loras = store.loras();
    std::printf("\nthe LoRAs: %lld\n", static_cast<long long>(loras.size()));
    for (const EnhanceLoraChoice& lora : loras) {
        std::printf("  %s (weight %d%s)\n", qPrintable(lora.name), lora.weight,
                    lora.triggerWords.isEmpty() ? "" : qPrintable(QStringLiteral(", trigger words: ") + lora.triggerWords));
        for (const EnhanceModelChoice& c : store.choices()) {
            const EnhanceLoraFit fit = store.loraFit(lora, c);
            const char* verdict = fit.verdict == EnhanceLoraFit::Verdict::Fits      ? "fits"
                                  : fit.verdict == EnhanceLoraFit::Verdict::Unknown ? "not known"
                                                                                     : "another model's";
            std::printf("      %-40s %s%s\n", qPrintable(c.name.left(40)), verdict,
                        fit.note.isEmpty() ? "" : qPrintable(QStringLiteral(" | ") + fit.note));
        }
    }
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    if (const int code = checktool::argumentsExit(argc, argv, {{"--download", 2}, {"--list", 2}}, kUsage); code >= 0)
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

    checkCivitaiLinks();
    checkDescriptions();
    checkStore(QDir(root).filePath(QStringLiteral("store")));
    checkLoras(QDir(root).filePath(QStringLiteral("loras")));
    checkDownloader(QDir(root).filePath(QStringLiteral("download")));
    return checktool::finish();
}
