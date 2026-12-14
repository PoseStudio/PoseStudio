// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file check_enhancestage.cpp
 * @brief CTest `enhance-stage-check`: the AI Enhance pass as one render's last step — the
 *        exposure keep (src/render/enhance/exposurekeep.h) on pictures made here, and the stage
 *        (enhancestage.h) driven through the process's service (enhanceservice.h) with the test
 *        helper (PoseStudioEnhanceFake) over stand-in model files.
 *
 * THE EXPOSURE KEEP: a picture lifted as a whole comes back to the render's mean; at a hard edge
 * between dark and light the correction follows the edge (no halo) where a plain blur of the
 * difference — the same filter with its edge test switched off — leaves one, which is the fault
 * the guide is for and is measured here too; detail the pass added is kept; the alpha is the
 * render's.
 *
 * THE HANDS' AND FEET'S MASKS (renderparts.h): a hand seen through a camera, half of it hidden by
 * something in front of it, in a perspective and an orthographic view; a foot hidden altogether.
 *
 * THE STAGE: a run, its result at the render's size with the render's alpha, compare, a second
 * run at another Strength, the prompt and the negative prompt, one stage's job ended by another's
 * and by a final render starting (the card released), a run stopped, a model whose files are not
 * there, and a copy with no helper. THE CLOSE-UPS: a render with a hand's mask, the hand's flesh
 * redrawn by a close-up and nothing else, none when they are off, and a run stopped among them. The stand-in models are a manifest written here whose files
 * are a few bytes each (a standard model is "installed" when its files are there at their size).
 */

#include "checktool.h"
#include "checktool_qt.h"

#include "enhanceservice.h"
#include "enhancestage.h"
#include "exposurekeep.h"
#include "pathrules.h"
#include "renderparts.h"
#include "testmodelfiles.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <functional>
#include <random>
#include <string_view>

#ifndef POSESTUDIO_ENHANCE_FAKE_PATH
#error "POSESTUDIO_ENHANCE_FAKE_PATH names the test helper (cmake/Tools.cmake)"
#endif

using checktool::check;
using checktool::note;
using checktool::section;
using namespace pose;

namespace {

const char* const kUsage =
    "Usage: PoseStudioEnhanceStageCheck\n"
    "       PoseStudioEnhanceStageCheck --keep <render> <enhanced> <out> [first]\n"
    "\n"
    "Checks the AI Enhance pass's last step: the exposure keep, and the stage run through the\n"
    "service with the test helper (PoseStudioEnhanceFake).\n"
    "\n"
    "--keep applies the exposure keep to two picture files (the enhanced one brought to the\n"
    "render's size) and writes the result: no check. \"first\" is the keep as first built\n"
    "(guided by the render, unweighted), for an A/B.\n";

/// The levers this tool sets, cleared first so that the caller's do not leak in.
const char* const kLevers[] = {
    "POSESTUDIO_ENHANCE_HELPER",          "POSESTUDIO_ENHANCE_MANIFESTS",      "POSESTUDIO_ENHANCE_MODELS_DIR",
    "POSESTUDIO_ENHANCE_USER_DIRS",       "POSESTUDIO_ENHANCE_FAKE_STEP_MS",   "POSESTUDIO_ENHANCE_FAKE_CRASH_AT",
    "POSESTUDIO_ENHANCE_FAKE_PROTOCOL",   "POSESTUDIO_ENHANCE_FAKE_MUTE",      "POSESTUDIO_ENHANCE_NO_KEEP",
};

bool waitFor(const std::function<bool()>& done, int ms) {
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        if (timer.elapsed() > ms) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(2);
    }
    return true;
}

// ---- pictures -------------------------------------------------------------------------------

using Picture = std::vector<std::uint8_t>; // RGBA8, tightly packed

double meanOf(const Picture& p, int x0, int x1, int y0, int y1, int width, int channel) {
    double sum = 0.0;
    int n = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            sum += p[(static_cast<std::size_t>(y) * width + x) * 4 + channel];
            ++n;
        }
    }
    return n > 0 ? sum / n : 0.0;
}

Picture keep(const Picture& render, const Picture& enhanced, int width, int height,
             const enhance::ExposureKeepSettings& settings = enhance::ExposureKeepSettings()) {
    Picture out(enhanced.size());
    const std::size_t stride = static_cast<std::size_t>(width) * 4;
    enhance::keepExposure(render.data(), stride, enhanced.data(), stride, out.data(), stride, width, height, settings);
    return out;
}

void checkExposureKeep() {
    section("the exposure keep");
    const int w = 256;
    const int h = 160;
    std::mt19937 random(7);
    std::uniform_int_distribution<int> grain(-8, 8);

    // (1) A picture lifted as a whole comes back to the render's tone.
    Picture render(static_cast<std::size_t>(w) * h * 4);
    Picture lifted(render.size());
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * w + x) * 4;
            const int v = 60 + (x * 120) / w; // a slow ramp
            for (int c = 0; c < 3; ++c) {
                render[i + c] = static_cast<std::uint8_t>(v);
                lifted[i + c] = static_cast<std::uint8_t>(std::clamp(v + 35 + grain(random), 0, 255));
            }
            render[i + 3] = static_cast<std::uint8_t>(x < 8 ? 0 : 255); // (a transparent strip)
            lifted[i + 3] = 255;
        }
    }
    Picture out = keep(render, lifted, w, h);
    const double renderMean = meanOf(render, 0, w, 0, h, w, 1);
    const double liftedMean = meanOf(lifted, 0, w, 0, h, w, 1);
    const double outMean = meanOf(out, 0, w, 0, h, w, 1);
    check(std::abs(outMean - renderMean) < 1.0, "a picture lifted by 35 levels comes back to the render's mean",
          QStringLiteral("render %1, lifted %2, kept %3").arg(renderMean, 0, 'f', 2).arg(liftedMean, 0, 'f', 2).arg(outMean, 0, 'f', 2));
    // (… and the pass's own grain is still there: its spread about the ramp is not smoothed away.)
    double spread = 0.0;
    for (int y = 20; y < h - 20; ++y) {
        for (int x = 20; x < w - 20; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * w + x) * 4;
            spread += std::abs(static_cast<int>(out[i + 1]) - static_cast<int>(render[i + 1]));
        }
    }
    spread /= static_cast<double>((w - 40) * (h - 40));
    check(spread > 3.0, "the pass's own detail is kept (mean departure from the render over 3 levels)",
          QStringLiteral("%1 levels").arg(spread, 0, 'f', 2));
    bool alphaKept = true;
    for (int y = 0; y < h && alphaKept; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * w + x) * 4;
            alphaKept = alphaKept && out[i + 3] == render[i + 3];
        }
    }
    check(alphaKept, "the alpha is the render's");

    // (2) A hard edge between dark and light, the pass lifting both sides: the correction follows
    // the edge. The render's pixels a few columns from the edge are where a halo would be.
    Picture step(render.size());
    Picture stepLifted(render.size());
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * w + x) * 4;
            const int v = x < w / 2 ? 30 : 210;
            const int lift = x < w / 2 ? 40 : 20; // (the pass brightened the shadows more)
            for (int c = 0; c < 3; ++c) {
                step[i + c] = static_cast<std::uint8_t>(v);
                stepLifted[i + c] = static_cast<std::uint8_t>(std::clamp(v + lift, 0, 255));
            }
            step[i + 3] = 255;
            stepLifted[i + 3] = 255;
        }
    }
    const auto worstNearEdge = [&](const Picture& p) {
        int worst = 0;
        for (int y = 10; y < h - 10; ++y) {
            for (int x = w / 2 - 12; x < w / 2 + 12; ++x) {
                const std::size_t i = (static_cast<std::size_t>(y) * w + x) * 4;
                worst = std::max(worst, std::abs(static_cast<int>(p[i + 1]) - static_cast<int>(step[i + 1])));
            }
        }
        return worst;
    };
    const Picture guided = keep(step, stepLifted, w, h);
    enhance::ExposureKeepSettings blur;
    blur.epsilon = 1.0e6; // (the edge test off: the filter is a plain blur of the difference)
    blur.moveTolerance = 0.0;
    const Picture blurred = keep(step, stepLifted, w, h, blur);
    const int guidedWorst = worstNearEdge(guided);
    const int blurredWorst = worstNearEdge(blurred);
    check(guidedWorst <= 3, "at a hard edge the tone is the render's on both sides (no halo)",
          QStringLiteral("worst %1 levels within 12 pixels of the edge").arg(guidedWorst));
    check(blurredWorst >= 8, "the same correction as a plain blur leaves a halo there (what the guide is for)",
          QStringLiteral("worst %1 levels").arg(blurredWorst));

    // (3) In place: the output may be the enhanced picture itself.
    Picture inPlace = lifted;
    const std::size_t stride = static_cast<std::size_t>(w) * 4;
    enhance::keepExposure(render.data(), stride, inPlace.data(), stride, inPlace.data(), stride, w, h);
    check(inPlace == out, "written in place, the result is the same");

    // (4) A MOVED EDGE: the pass redrew a bright bar six pixels to the right of where the render
    // has it, and lifted the backdrop by 20 levels with some grain. Where the render has the bar
    // and the pass the backdrop (the strip the bar left), the keep must give the backdrop the
    // render's tone — not paint the render's bar back in as a ghost; where the pass has the bar
    // and the render the backdrop (the strip it moved into), the bar must stay a bar.
    Picture barRender(render.size());
    Picture barMoved(render.size());
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * w + x) * 4;
            const bool inRender = x >= 100 && x < 140;
            const bool inPass = x >= 106 && x < 146;
            for (int c = 0; c < 3; ++c) {
                barRender[i + c] = static_cast<std::uint8_t>(inRender ? 200 : 60);
                barMoved[i + c] = static_cast<std::uint8_t>(std::clamp((inPass ? 215 : 80) + grain(random) / 2, 0, 255));
            }
            barRender[i + 3] = 255;
            barMoved[i + 3] = 255;
        }
    }
    const auto stripMean = [&](const Picture& p, int x0, int x1) { return meanOf(p, x0, x1, 20, h - 20, w, 1); };
    const Picture barKept = keep(barRender, barMoved, w, h);
    enhance::ExposureKeepSettings asFirst;
    asFirst.moveTolerance = 0.0;
    asFirst.guideByRender = true;
    const Picture barFirst = keep(barRender, barMoved, w, h, asFirst);
    const double leftNow = stripMean(barKept, 101, 105);
    const double rightNow = stripMean(barKept, 141, 145);
    const double leftFirst = stripMean(barFirst, 101, 105);
    const double rightFirst = stripMean(barFirst, 141, 145);
    check(leftNow < 90.0 && rightNow > 170.0,
          "where the pass moved an edge, no ghost of the render's edge is painted back",
          QStringLiteral("the strip the bar left %1 (backdrop 60), the strip it moved into %2 (bar 200)")
              .arg(leftNow, 0, 'f', 1).arg(rightNow, 0, 'f', 1));
    check(leftFirst > 110.0 || rightFirst < 150.0,
          "the keep as first built (guided by the render, unweighted) paints the ghost there (what the weights are for)",
          QStringLiteral("the strips %1 and %2").arg(leftFirst, 0, 'f', 1).arg(rightFirst, 0, 'f', 1));
    const double backdropNow = stripMean(barKept, 20, 80);
    check(std::abs(backdropNow - 60.0) < 1.5, "the lifted backdrop comes back to the render's tone beside it",
          QStringLiteral("%1 (render 60, pass 80)").arg(backdropNow, 0, 'f', 2));
}

// ---- the stage ------------------------------------------------------------------------------

/// A standard model of three tiny files, installed or not.
/// A quad (two triangles) at depth @p z, from (x0, y0) to (x1, y1), into @p positions / @p indices.
void addQuad(std::vector<float>& positions, std::vector<std::uint32_t>& indices, float x0, float y0, float x1, float y1,
             float z) {
    const std::uint32_t base = static_cast<std::uint32_t>(positions.size() / 3);
    const float corners[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    for (const auto& c : corners) {
        positions.push_back(c[0]);
        positions.push_back(c[1]);
        positions.push_back(z);
    }
    for (std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) {
        indices.push_back(base + i);
    }
}

void checkRenderParts() {
    section("the hands' and feet's masks in a render");
    // A camera at z = 5 looking down -Z, 60 degrees of view, a picture of 100 x 100.
    renderapi::Camera camera;
    camera.cameraToWorld[14] = 5.0f;
    camera.fovY = 60.0f * 3.14159265f / 180.0f;
    // A left hand: a quad a metre across at z = 0. Something in front of it at z = 1 covers its
    // right half; a right foot at z = -3 hidden behind a wall at z = -1.
    std::vector<float> handP, frontP, footP, wallP;
    std::vector<std::uint32_t> handI, frontI, footI, wallI;
    addQuad(handP, handI, -0.5f, -0.5f, 0.5f, 0.5f, 0.0f);
    addQuad(frontP, frontI, 0.0f, -1.0f, 1.0f, 1.0f, 1.0f);
    addQuad(footP, footI, -0.3f, -0.3f, 0.3f, 0.3f, -3.0f);
    addQuad(wallP, wallI, -3.0f, -3.0f, 3.0f, 3.0f, -1.0f);
    const std::vector<std::uint8_t> handL(4, kRenderPartLeftHand);
    const std::vector<std::uint8_t> footL(4, kRenderPartRightFoot);
    const auto mesh = [](const std::vector<float>& p, const std::vector<std::uint32_t>& i, const std::uint8_t* labels) {
        RenderPartMesh m;
        m.positions = p.data();
        m.vertexCount = p.size() / 3;
        m.indices = i.data();
        m.indexCount = i.size();
        m.labels = labels;
        return m;
    };
    const std::vector<RenderPartMesh> scene = {mesh(handP, handI, handL.data()), mesh(frontP, frontI, nullptr),
                                               mesh(footP, footI, footL.data()), mesh(wallP, wallI, nullptr)};
    const std::vector<RenderPart> parts = findRenderParts(scene, camera, 100, 100);
    check(parts.size() == 1 && parts[0].label == kRenderPartLeftHand, "the hand is found, the hidden foot is not",
          QString::number(parts.size()));
    if (parts.size() == 1) {
        const RenderPart& hand = parts[0];
        const auto at = [&](int x, int y) {
            const int lx = x - hand.x;
            const int ly = y - hand.y;
            return (lx < 0 || ly < 0 || lx >= hand.width || ly >= hand.height)
                       ? -1
                       : static_cast<int>(hand.mask[static_cast<std::size_t>(ly) * hand.width + lx]);
        };
        // (The hand spans pixels 41.3 to 58.7 each way; what is in front of it, from 50 rightwards.)
        check(hand.x <= 41 && hand.x + hand.width >= 59, "its box spans the hand",
              QStringLiteral("%1 + %2").arg(hand.x).arg(hand.width));
        check(at(45, 50) == 255 && at(48, 45) == 255, "where the hand is seen, the mask is whole");
        check(at(53, 50) == 0 && at(57, 55) == 0, "where something in front hides it, nothing");
        check(at(41, 50) > 0 && at(41, 50) < 255, "its edge is the silhouette's coverage", QString::number(at(41, 50)));
        check(hand.pixels > 130 && hand.pixels < 170, "the flesh seen: about 8.7 x 17.3 pixels",
              QString::number(hand.pixels));
    }
    // With nothing in front of it, the whole hand.
    const std::vector<RenderPart> open = findRenderParts({scene[0]}, camera, 100, 100);
    check(open.size() == 1 && open[0].pixels > 280 && open[0].pixels < 320, "unhidden: the whole hand (about 17.3 squared)",
          open.empty() ? QString() : QString::number(open[0].pixels));
    // Orthographic: 2 metres of height over 100 pixels — the hand is 50 pixels across.
    renderapi::Camera ortho = camera;
    ortho.orthoHeight = 2.0f;
    const std::vector<RenderPart> flat = findRenderParts({scene[0]}, ortho, 100, 100);
    check(flat.size() == 1 && flat[0].pixels > 2400 && flat[0].pixels < 2600, "orthographic: 50 x 50 pixels",
          flat.empty() ? QString() : QString::number(flat[0].pixels));
    // Too much of the picture: no close-up could enlarge it.
    renderapi::Camera near = camera;
    near.cameraToWorld[14] = 1.0f;
    check(findRenderParts({scene[0]}, near, 100, 100).empty(), "a hand filling the picture is left out");
    // A hand that hides nothing is no hand seen (a cut-out card, a clear shell).
    RenderPartMesh clear = scene[0];
    clear.hides = false;
    check(findRenderParts({clear}, camera, 100, 100).empty(), "a mesh that hides nothing shows no flesh");
}

void writeModels(const QString& manifests, const QString& standard, bool installed) {
    QDir().mkpath(manifests);
    // (The models folder laid out as a ComfyUI models folder is: each file in the folder of its role.)
    for (const char* folder : {"diffusion_models", "text_encoders", "vae"})
        QDir().mkpath(QDir(standard).filePath(QLatin1String(folder)));
    // (The diffusion file is a small model whose layers have sizes, so a LoRA can be matched to it:
    // enhancemodelstore.h's THE LORAS. The manifest's "bytes" is its size.)
    const QString diffusion = QDir(standard).filePath(QStringLiteral("diffusion_models/test-diffusion.gguf"));
    testmodels::writeGgufShaped(diffusion.toStdWString(), testmodels::shapedModel(32), "flux");
    const qint64 diffusionBytes = QFileInfo(diffusion).size();
    QByteArray manifest = R"({
  "format": "posestudio.enhance-model", "version": 1, "id": "test-model", "name": "Test Model", "family": "Flux.2 klein",
  "about": "A stand-in.",
  "files": [
    {"role": "diffusion", "name": "test-diffusion.gguf", "url": "https://example.invalid/d.gguf", "sha256": "0000000000000000000000000000000000000000000000000000000000000000", "bytes": 64, "license": "Apache-2.0", "source": "https://example.invalid"},
    {"role": "textEncoder", "name": "test-encoder.gguf", "url": "https://example.invalid/t.gguf", "sha256": "0000000000000000000000000000000000000000000000000000000000000000", "bytes": 48, "license": "Apache-2.0", "source": "https://example.invalid"},
    {"role": "vae", "name": "test-vae.safetensors", "url": "https://example.invalid/v.safetensors", "sha256": "0000000000000000000000000000000000000000000000000000000000000000", "bytes": 32, "license": "Apache-2.0", "source": "https://example.invalid"}
  ],
  "defaults": {"recipe": "edit", "steps": 8, "cfg": 1.0, "sampler": "euler", "prompt": "a test", "negative": "",
               "negativeCfg": 1.5, "denoise": [0.4, 0.8], "strength": 50, "maxPixels": 1048576, "flashAttention": true,
               "closeups": {"hand": "a test hand", "foot": "a test foot", "denoise": [0.4, 0.6], "size": 512}}
})";
    manifest.replace("\"bytes\": 64", "\"bytes\": " + QByteArray::number(diffusionBytes));
    checktool::writeFile(QDir(manifests).filePath(QStringLiteral("test-model.json")), manifest);
    checktool::writeFile(QDir(manifests).filePath(QStringLiteral("families.json")),
                         R"({"format": "posestudio.enhance-families", "version": 1, "families": {},
                             "default": {"recipe": "img2img", "steps": 20, "cfg": 5.0, "sampler": "euler",
                                         "prompt": "a test", "negative": "", "denoise": [0.3, 0.6], "strength": 50,
                                         "maxPixels": 1048576, "flashAttention": true}})");
    checktool::writeFile(QDir(standard).filePath(QStringLiteral("text_encoders/test-encoder.gguf")), QByteArray(48, 't'));
    if (installed) {
        checktool::writeFile(QDir(standard).filePath(QStringLiteral("vae/test-vae.safetensors")), QByteArray(32, 'v'));
    } else {
        QFile::remove(QDir(standard).filePath(QStringLiteral("vae/test-vae.safetensors")));
    }
}

QImage testRender() {
    QImage image(96, 64, QImage::Format_RGBA8888);
    for (int y = 0; y < image.height(); ++y) {
        uchar* row = image.scanLine(y);
        for (int x = 0; x < image.width(); ++x) {
            row[4 * x + 0] = static_cast<uchar>(40 + x);
            row[4 * x + 1] = static_cast<uchar>(60 + y);
            row[4 * x + 2] = static_cast<uchar>(90);
            row[4 * x + 3] = static_cast<uchar>(x < 4 ? 0 : 255);
        }
    }
    return image;
}

bool waitIdle(EnhanceStage& stage, int ms = 30000) {
    return waitFor([&] { return !stage.running(); }, ms);
}

int maxDifference(const QImage& a, const QImage& b) {
    if (a.size() != b.size()) {
        return 999;
    }
    const QImage x = a.convertToFormat(QImage::Format_RGBA8888);
    const QImage y = b.convertToFormat(QImage::Format_RGBA8888);
    int worst = 0;
    for (int row = 0; row < x.height(); ++row) {
        const uchar* p = x.constScanLine(row);
        const uchar* q = y.constScanLine(row);
        for (int i = 0; i < x.width() * 4; ++i) {
            worst = std::max(worst, std::abs(static_cast<int>(p[i]) - static_cast<int>(q[i])));
        }
    }
    return worst;
}

void checkStage(const QString& root) {
    section("the stage, through the service, with the test helper");
    const QString manifests = QDir(root).filePath(QStringLiteral("manifests"));
    const QString standard = QDir(root).filePath(QStringLiteral("standard"));
    writeModels(manifests, standard, true);
    qputenv("POSESTUDIO_ENHANCE_HELPER", QByteArray(POSESTUDIO_ENHANCE_FAKE_PATH));
    qputenv("POSESTUDIO_ENHANCE_MANIFESTS", manifests.toUtf8());
    qputenv("POSESTUDIO_ENHANCE_MODELS_DIR", standard.toUtf8());

    EnhanceService* service = EnhanceService::instance();
    service->refresh();
    const QString key = service->pickChoice(QString());
    const EnhanceModelChoice* choice = service->choice(key);
    if (!check(choice != nullptr && choice->ready, "the stand-in standard model is listed and can run",
               key + QStringLiteral(" ") + service->store().problems().join(QStringLiteral("; "))
                   + (choice != nullptr ? QStringLiteral(" ") + choice->note : QString()))) {
        return;
    }
    // (A copy: the service's list is read again whenever it reads its files — the standard model's
    // diffusion file among them, for the LoRAs — and a pointer into it does not outlive that.)
    const EnhanceRecipe recipe = choice->recipe;

    // (The pass's picture as it is: the stand-in only changes the picture's TONE, which the
    // exposure keep takes back — checked on its own below.)
    qputenv("POSESTUDIO_ENHANCE_NO_KEEP", "1");
    const QImage render = testRender();
    EnhanceStage stage;
    int runningChanges = 0;
    QObject::connect(&stage, &EnhanceStage::runningChanged, &stage, [&](bool) { ++runningChanges; });
    EnhanceSettings settings;
    settings.strength = 50;
    stage.setSettings(settings);
    check(stage.state() == EnhanceStage::State::Idle && !stage.hasPicture(), "no render yet: idle");
    check(!stage.run() && !stage.running(), "asked with no render: nothing runs");
    stage.setPicture(render);
    check(!stage.running() && stage.state() == EnhanceStage::State::Idle && stage.shown() == render,
          "a render handed over: shown, and nothing runs until asked (Render AI)");
    settings.strength = 55;
    stage.setSettings(settings);
    settings.strength = 50;
    stage.setSettings(settings);
    check(!stage.running(), "a setting changed: nothing runs");
    check(stage.run() && stage.running(), "asked: the pass runs");
    check(!stage.showsEnhanced() && stage.shown() == render, "… and the render is shown meanwhile");
    check(waitIdle(stage) && stage.state() == EnhanceStage::State::Done, "the pass finishes",
          stage.message());
    check(runningChanges == 2, "running was said twice (on, then off): the session counts it as a render",
          QString::number(runningChanges));
    check(stage.showsEnhanced() && stage.shown().size() == render.size(), "the result is shown at the render's size");
    bool alphaKept = true;
    const QImage shown = stage.shown().convertToFormat(QImage::Format_RGBA8888);
    for (int y = 0; y < render.height(); ++y) {
        for (int x = 0; x < render.width(); ++x) {
            alphaKept = alphaKept && shown.constScanLine(y)[4 * x + 3] == render.constScanLine(y)[4 * x + 3];
        }
    }
    check(alphaKept, "with the render's alpha");
    check(maxDifference(stage.shown(), render) > 10, "and it is not the render (the stand-in alters every picture)");
    check(stage.enhancedStrength() == 50, "kept with the Strength it was made at");

    const QImage enhanced = stage.enhanced();

    // Compare.
    stage.setComparing(true);
    check(!stage.showsEnhanced() && stage.shown() == render, "compare held: the render is shown");
    stage.setComparing(false);
    check(stage.showsEnhanced(), "compare let go: the result again");

    // A second run at another Strength: set, nothing runs; asked, the last result stands in until
    // the new one lands.
    settings.strength = 20;
    stage.setSettings(settings);
    check(!stage.running() && stage.enhancedStrength() == 50 && maxDifference(stage.shown(), enhanced) == 0,
          "another Strength set: nothing runs, the result made at 50 still shown");
    stage.run();
    check(stage.running() && maxDifference(stage.shown(), enhanced) == 0,
          "asked: the pass runs again, the last result shown meanwhile");
    check(waitIdle(stage) && stage.enhancedStrength() == 20, "… and its result is kept at 20");
    check(maxDifference(stage.enhanced(), enhanced) > 0, "a weaker pass is another picture");
    check(stage.run() && !stage.running() && stage.state() == EnhanceStage::State::Done,
          "asked again at the same settings: the result kept, no run");

    // The exposure keep on the pass's result: the stand-in's change is all tone, and comes back.
    qunsetenv("POSESTUDIO_ENHANCE_NO_KEEP");
    settings.strength = 60;
    stage.setSettings(settings);
    stage.run();
    check(waitIdle(stage) && stage.state() == EnhanceStage::State::Done, "a run with the exposure keep");
    {
        const QImage kept = stage.shown().convertToFormat(QImage::Format_RGBA8888);
        double sum = 0.0;
        for (int y = 0; y < render.height(); ++y) {
            for (int i = 0; i < render.width() * 4; i += 4) {
                for (int c = 0; c < 3; ++c) {
                    sum += kept.constScanLine(y)[i + c] - render.constScanLine(y)[i + c];
                }
            }
        }
        const double meanShift = sum / (3.0 * render.width() * render.height());
        check(std::abs(meanShift) < 2.0, "the exposure keep takes the stand-in's change of tone back (mean within 2 levels)",
              QStringLiteral("%1 levels").arg(meanShift, 0, 'f', 2));
    }

    // A TRANSPARENT RENDER (2026-12-13): black under an alpha of 0 where the scene covers nothing,
    // where the pass — given the render flattened — saw the viewport's grey. The keep is made
    // against what the pass SAW: made against the render's own colors it read the empty part as a
    // picture the pass had lightened by the whole grey, and took that out of the figure all along
    // its outline (a dark line round every transparent render: POSESTUDIO_ENHANCE_KEEP_TO_RENDER).
    {
        const int side = 256;
        const double radius = 80.0;
        QImage cutout(side, side, QImage::Format_RGBA8888);
        cutout.fill(Qt::transparent);
        for (int y = 0; y < side; ++y) {
            uchar* row = cutout.scanLine(y);
            for (int x = 0; x < side; ++x) {
                // (A disc with an antialiased outline three pixels wide, OF THE FLATTEN GREY ITSELF:
                // flattened, the picture is one even grey, the stand-in changes all of it alike, and
                // the whole of that change is tone the keep takes back — so anything left at the
                // outline is the keep's own doing. A figure of another tone would also show what
                // the stand-in, which turns contrast over, does to an edge: not the matter here.)
                const double d = std::hypot(x - 127.5, y - 127.5);
                const int alpha = static_cast<int>(std::lround(255.0 * std::clamp((radius + 1.5 - d) / 3.0, 0.0, 1.0)));
                if (alpha > 0) {
                    row[4 * x + 0] = 0x3E;
                    row[4 * x + 1] = 0x40;
                    row[4 * x + 2] = 0x42;
                    row[4 * x + 3] = static_cast<uchar>(alpha);
                }
            }
        }
        EnhanceStage transparent;
        transparent.setSettings(settings); // (at 60, with the keep)
        transparent.setPicture(cutout);
        transparent.run();
        check(waitIdle(transparent) && transparent.state() == EnhanceStage::State::Done, "a transparent render's pass finishes",
              transparent.message());
        const QImage result = transparent.shown().convertToFormat(QImage::Format_RGBA8888);
        double band = 0.0, middle = 0.0, edge = 0.0;
        int    bandCount = 0, middleCount = 0, edgeCount = 0;
        bool   alphaSame = result.size() == cutout.size();
        for (int y = 0; alphaSame && y < side; ++y) {
            const uchar* r = result.constScanLine(y);
            const uchar* c = cutout.constScanLine(y);
            for (int x = 0; x < side; ++x) {
                alphaSame = alphaSame && r[4 * x + 3] == c[4 * x + 3];
                const double d = std::hypot(x - 127.5, y - 127.5);
                const double off = (r[4 * x] - c[4 * x] + r[4 * x + 1] - c[4 * x + 1] + r[4 * x + 2] - c[4 * x + 2]) / 3.0;
                if (c[4 * x + 3] > 0 && c[4 * x + 3] < 255) {
                    edge += std::abs(off);
                    ++edgeCount;
                } else if (c[4 * x + 3] == 255 && d > radius - 12.0) {
                    band += off;
                    ++bandCount;
                } else if (d < 40.0) {
                    middle += off;
                    ++middleCount;
                }
            }
        }
        band /= std::max(1, bandCount);
        middle /= std::max(1, middleCount);
        edge /= std::max(1, edgeCount);
        check(alphaSame, "… with the render's alpha");
        check(std::abs(middle) < 3.0, "its middle keeps the render's tone", QStringLiteral("%1 levels").arg(middle, 0, 'f', 2));
        check(std::abs(band - middle) < 3.0, "and so does the figure along its outline: no dark line round it",
              QStringLiteral("%1 levels against the middle's %2").arg(band, 0, 'f', 2).arg(middle, 0, 'f', 2));
        check(edge < 8.0, "the partly covered pixels of the outline keep the figure's color, not its mix with the flatten grey",
              QStringLiteral("%1 levels").arg(edge, 0, 'f', 2));
    }

    // THE BACKDROP KEPT: a render over an image backdrop hands the stage its coverage, and with
    // "Keep the backdrop as it is" the pass's picture is laid over the render by it, feathered.
    qputenv("POSESTUDIO_ENHANCE_NO_KEEP", "1");
    {
        QImage coverage(render.size(), QImage::Format_Grayscale8);
        coverage.fill(0);
        const int seam = coverage.width() / 2;
        for (int y = 0; y < coverage.height(); ++y) {
            std::fill_n(coverage.scanLine(y), seam, static_cast<uchar>(255)); // (the figure: the left half)
        }
        // How far two pictures differ in the columns [from, to).
        const auto columnsDiffer = [](const QImage& a, const QImage& b, int from, int to) {
            const QImage x = a.convertToFormat(QImage::Format_RGBA8888);
            const QImage y = b.convertToFormat(QImage::Format_RGBA8888);
            int worst = 0;
            for (int row = 0; row < x.height(); ++row) {
                for (int i = 4 * from; i < 4 * to; ++i) {
                    worst = std::max(worst, std::abs(static_cast<int>(x.constScanLine(row)[i]) - static_cast<int>(y.constScanLine(row)[i])));
                }
            }
            return worst;
        };
        EnhanceStage backdrop;
        EnhanceSettings kept = settings; // (at 60)
        kept.keepBackdrop = true;
        backdrop.setSettings(kept);
        backdrop.setPicture(render, coverage);
        check(backdrop.hasBackdropMatte(), "a render over a backdrop hands the stage its coverage");
        backdrop.run();
        check(waitIdle(backdrop) && backdrop.state() == EnhanceStage::State::Done, "the pass over a backdrop finishes",
              backdrop.message());
        const int margin = 8; // (the feather: two box blurs of 2 pixels on a picture this size)
        const int width = render.width();
        check(columnsDiffer(backdrop.shown(), render, seam + margin, width) == 0,
              "\"keep the backdrop\": where the render covers nothing, the render's own backdrop is shown, to the level");
        check(columnsDiffer(backdrop.shown(), backdrop.enhanced(), 0, seam - margin) == 0,
              "… and where it covers the figure, the pass's picture");
        const int middle = columnsDiffer(backdrop.shown(), render, seam - 1, seam + 1);
        check(middle > 0 && middle < columnsDiffer(backdrop.enhanced(), render, seam - 1, seam + 1),
              "at the seam the two are blended (a feathered edge, no cut line)", QString::number(middle));
        kept.keepBackdrop = false;
        backdrop.setSettings(kept);
        check(!backdrop.running() && maxDifference(backdrop.shown(), backdrop.enhanced()) == 0,
              "\"enhance the backdrop too\": the pass's whole picture — and switching ran nothing");
        kept.keepBackdrop = true;
        backdrop.setSettings(kept);
        check(!backdrop.running() && columnsDiffer(backdrop.shown(), render, seam + margin, width) == 0,
              "switched back: the backdrop kept again, still no run");
        EnhanceStage plainStage;
        plainStage.setSettings(kept);
        plainStage.setPicture(render);
        plainStage.run();
        check(!plainStage.hasBackdropMatte() && waitIdle(plainStage) && maxDifference(plainStage.shown(), plainStage.enhanced()) == 0,
              "a render with no backdrop is enhanced whole, whatever the choice");
    }
    qunsetenv("POSESTUDIO_ENHANCE_NO_KEEP");


    // THE PROMPT (2026-12-12, the Render window's Prompt row): the model's own unless the settings
    // give one; a result is kept with the prompt it was made with.
    check(stage.runPrompt() == QLatin1String("a test") && stage.enhancedPrompt() == QLatin1String("a test"),
          "with no prompt of its own, the pass runs with the model's", stage.enhancedPrompt());
    settings.prompt = QStringLiteral("  a test \n");
    stage.setSettings(settings);
    stage.run();
    check(!stage.running() && stage.state() == EnhanceStage::State::Done,
          "the model's own prompt given in so many words (white space aside) is the same prompt: no run");
    const QImage beforePrompt = stage.enhanced();
    settings.prompt = QStringLiteral("make the light warmer");
    stage.setSettings(settings);
    check(!stage.running(), "another prompt set: nothing runs");
    stage.run();
    check(stage.running() && stage.runPrompt() == QLatin1String("make the light warmer"),
          "asked: the pass runs again, with it", stage.runPrompt());
    check(stage.showsEnhanced() && maxDifference(stage.shown(), beforePrompt) == 0,
          "… the last result shown as it is meanwhile");
    check(waitIdle(stage) && stage.enhancedPrompt() == QLatin1String("make the light warmer")
              && stage.enhancedStrength() == settings.strength,
          "… and its result is kept with the prompt it was made with");
    settings.strength = 40;
    stage.setSettings(settings);
    stage.run();
    check(stage.running() && stage.runPrompt() == QLatin1String("make the light warmer"),
          "a new Strength keeps the prompt");
    waitIdle(stage);
    settings.prompt.clear();
    stage.setSettings(settings);
    stage.run();
    check(stage.running() && stage.runPrompt() == QLatin1String("a test"), "no prompt again: a run with the model's own");
    waitIdle(stage);

    // THE NEGATIVE PROMPT: the model's own (none here) until the settings say another; another
    // one is another result, run when asked; the model runs at cfg 1, and gets its negativeCfg
    // for a run with one.
    check(EnhanceStage::effectiveNegative(settings, recipe).isEmpty(), "the model's own negative prompt: none");
    check(recipe.cfgFor(QString()) == 1.0 && recipe.cfgFor(QStringLiteral("spots")) == 1.5,
          "the model runs at cfg 1, and at its negativeCfg 1.5 with a negative prompt");
    settings.negativeIsOwn = false;
    settings.negative = QStringLiteral("  blemishes, spots  ");
    stage.setSettings(settings);
    check(!stage.running() && EnhanceStage::effectiveNegative(settings, recipe) == QLatin1String("blemishes, spots"),
          "a negative prompt set: nothing runs; it is given trimmed");
    stage.run();
    check(stage.running(), "asked: a run (a result without it is no result with it)");
    check(waitIdle(stage) && stage.enhancedNegative() == QLatin1String("blemishes, spots"),
          "… kept with the negative prompt it was made with");
    check(stage.run() && !stage.running(), "asked again: the result kept");
    settings.negativeIsOwn = true;
    settings.negative.clear();
    stage.setSettings(settings);

    // THE LORAS (2026-12-13): the chosen LoRAs that fit the run's model go with it at their weights
    // (the stand-in raises every value by 20 x the sum of the weights); one made for another model
    // is left out and named; a result is kept with its LoRAs, and others are another result.
    {
        qputenv("POSESTUDIO_ENHANCE_NO_KEEP", "1"); // (the keep would take the stand-in's lift back)
        const QString fits = QDir(standard).filePath(QStringLiteral("loras/Fits.safetensors"));
        const QString other = QDir(standard).filePath(QStringLiteral("loras/Other.safetensors"));
        QDir().mkpath(QFileInfo(fits).path());
        check(testmodels::writeSafetensorsShaped(fits.toStdWString(), testmodels::shapedLora(32))
                  && testmodels::writeSafetensorsShaped(other.toStdWString(), testmodels::shapedLora(48)),
              "two LoRAs in the loras folder: one for this model, one for another");
        service->refresh();
        const QString fitsKey = PathRules::cleanedPath(fits);
        const QString otherKey = PathRules::cleanedPath(other);
        const bool read = waitFor([&] {
            return !service->probing() && service->lora(fitsKey) != nullptr && service->lora(otherKey) != nullptr;
        }, 30000);
        check(read && service->loras().size() == 2, "the service lists them once the helper has read them",
              QString::number(service->loras().size()));
        check(service->loraFit(fitsKey, key).verdict == EnhanceLoraFit::Verdict::Fits
                  && service->loraFit(otherKey, key).verdict == EnhanceLoraFit::Verdict::DoesNotFit,
              "the one fits the standard model, the other is for another model", service->loraFit(otherKey, key).note);
        check(service->loraFit(QDir(standard).filePath(QStringLiteral("loras/gone.safetensors")), key).verdict
                  == EnhanceLoraFit::Verdict::DoesNotFit,
              "a LoRA that is not in the loras folder is no LoRA to run with");

        settings.strength = 50;
        settings.loras.clear();
        stage.setSettings(settings);
        stage.run();
        check(waitIdle(stage) && stage.state() == EnhanceStage::State::Done && stage.enhancedLoras().isEmpty(),
              "a result at 50 with no LoRA");
        const QImage withoutLoras = stage.enhanced();

        settings.loras = {{fitsKey, 50}, {QString(), 100}};
        stage.setSettings(settings);
        check(!stage.running(), "a LoRA chosen: nothing runs");
        stage.run();
        check(stage.running(), "asked: a run (a result without it is no result with it)");
        check(waitIdle(stage) && stage.state() == EnhanceStage::State::Done, "… which finishes", stage.message());
        check(stage.enhancedLoras().size() == 1 && PathRules::samePath(stage.enhancedLoras().front().path, fits)
                  && std::abs(stage.enhancedLoras().front().weight - 0.5) < 1e-9 && stage.leftOutLoras().isEmpty(),
              "the result is kept with the LoRA it was made with, at 50 % = 0.5; the empty slot is no LoRA");
        check(maxDifference(stage.enhanced(), withoutLoras) == 10,
              "the helper ran with it: every value raised by 20 x 0.5",
              QString::number(maxDifference(stage.enhanced(), withoutLoras)));
        check(stage.run() && !stage.running(), "asked again: the result kept, no run");

        settings.loras = {{fitsKey, 50}, {otherKey, 100}};
        stage.setSettings(settings);
        stage.run();
        check(stage.running() || stage.state() == EnhanceStage::State::Done,
              "another LoRA chosen beside it: asked, it is another result");
        waitIdle(stage);
        check(stage.state() == EnhanceStage::State::Done && stage.enhancedLoras().size() == 1
                  && stage.leftOutLoras().size() == 1 && stage.leftOutLoras().front().startsWith(QLatin1String("Other"))
                  && maxDifference(stage.enhanced(), withoutLoras) == 10,
              "a LoRA made for another model is left out of the run, and named with why",
              stage.leftOutLoras().join(QStringLiteral("; ")));

        settings.loras = {{fitsKey, 100}, {fitsKey, 50}};
        stage.setSettings(settings);
        stage.run();
        waitIdle(stage); // (first: the detail below is read when the check is made)
        check(stage.enhancedLoras().size() == 1 && std::abs(stage.enhancedLoras().front().weight - 1.0) < 1e-9
                  && maxDifference(stage.enhanced(), withoutLoras) == 20,
              "the same LoRA in both slots goes once, at the first slot's weight",
              QString::number(maxDifference(stage.enhanced(), withoutLoras)));

        settings.loras.clear();
        stage.setSettings(settings);
        stage.run();
        check(waitIdle(stage) && stage.enhancedLoras().isEmpty() && maxDifference(stage.enhanced(), withoutLoras) == 0,
              "the LoRAs taken off: the picture without them, to the pixel");
        QFile::remove(fits);
        QFile::remove(other);
        service->refresh();
        waitFor([&] { return !service->probing(); }, 30000);
        qunsetenv("POSESTUDIO_ENHANCE_NO_KEEP");
    }

    // THE SEED (2026-12-14): the settings' seed goes to the helper (the stand-in speckles a picture
    // made at any seed but 42 by up to three levels, by its place and the seed); a result is kept
    // with its seed, another seed is another result, and the seed back is the picture back.
    {
        qputenv("POSESTUDIO_ENHANCE_NO_KEEP", "1"); // (the picture as the helper made it)
        settings.strength = 50;
        settings.seed = kDefaultEnhanceSeed;
        stage.setSettings(settings);
        stage.run();
        bool finished = waitIdle(stage); // (apart: a check's detail is read before its condition)
        check(finished && stage.state() == EnhanceStage::State::Done && stage.enhancedSeed() == 42,
              "a result at the default seed, 42", QString::number(stage.enhancedSeed()));
        const QImage at42 = stage.enhanced();

        settings.seed = 7;
        stage.setSettings(settings);
        check(!stage.running() && stage.enhancedSeed() == 42, "another seed set: nothing runs");
        stage.run();
        check(stage.running(), "asked: a run (a result at 42 is no result at 7)");
        finished = waitIdle(stage);
        check(finished && stage.state() == EnhanceStage::State::Done && stage.enhancedSeed() == 7,
              "… kept with the seed it was made at", QString::number(stage.enhancedSeed()));
        const int apart = maxDifference(stage.enhanced(), at42);
        check(apart >= 1 && apart <= 3, "the helper ran at it: another picture, by the stand-in's speckle",
              QString::number(apart));
        check(stage.run() && !stage.running(), "asked again at the same seed: the result kept, no run");

        settings.seed = 42;
        stage.setSettings(settings);
        stage.run();
        check(waitIdle(stage) && stage.enhancedSeed() == 42 && maxDifference(stage.enhanced(), at42) == 0,
              "the seed back: the first picture, to the pixel");

        settings.seed = 5000000000LL;
        stage.setSettings(settings);
        check(stage.settings().seed == kMostEnhanceSeed, "a seed past the range is cut to its end",
              QString::number(stage.settings().seed));
        settings.seed = -5;
        stage.setSettings(settings);
        check(stage.settings().seed == 0, "and one under it to 0", QString::number(stage.settings().seed));

        // The exposure keep gives the render's TONE back; a seed's change is detail, and stays.
        // (At another Strength: at 50 and 42 the result made without the keep is kept, no run.)
        qunsetenv("POSESTUDIO_ENHANCE_NO_KEEP");
        settings.strength = 45;
        settings.seed = 42;
        stage.setSettings(settings);
        stage.run();
        finished = waitIdle(stage);
        const QImage kept42 = stage.enhanced();
        settings.seed = 7;
        stage.setSettings(settings);
        stage.run();
        finished = waitIdle(stage) && finished;
        const int keptApart = maxDifference(stage.enhanced(), kept42);
        check(finished && keptApart > 0, "with the keep: another seed is still another picture",
              QString::number(keptApart));
        settings.strength = 50;
        settings.seed = kDefaultEnhanceSeed;
        stage.setSettings(settings);
    }

    // One stage's job ended by another's.
    qputenv("POSESTUDIO_ENHANCE_FAKE_STEP_MS", "200");
    service->releaseCard(QStringLiteral("a slower helper")); // (the helper reads its lever when it starts)
    EnhanceStage other;
    settings.strength = 70;
    stage.setSettings(settings);
    stage.run();
    check(stage.running(), "a run at 70 (slow)");
    waitFor([&] { return false; }, 300);
    other.setSettings(settings);
    other.setPicture(render);
    other.run();
    check(stage.state() == EnhanceStage::State::Interrupted && !stage.message().isEmpty(),
          "another stage's run ends it: interrupted, not failed, and it says by what", stage.message());
    check(waitIdle(other) && other.state() == EnhanceStage::State::Done, "the other's run finishes");

    // A final render starting releases the card.
    stage.run();
    check(stage.running(), "run again");
    waitFor([&] { return false; }, 300);
    service->releaseCard(QStringLiteral("A render started."));
    check(stage.state() == EnhanceStage::State::Interrupted && stage.message() == QStringLiteral("A render started."),
          "a render starting ends the pass: interrupted, and it says why", stage.message());

    // STOPPED (the Render window's Esc, 2026-12-12): the job ended, the picture shown as it was —
    // the result kept from an earlier run — and asked again, the pass runs again.
    const QImage keptResult = stage.enhanced();
    stage.run();
    check(stage.running(), "run again, to be stopped");
    waitFor([&] { return false; }, 300);
    stage.stop();
    check(stage.state() == EnhanceStage::State::Stopped && !stage.running() && !service->runningFor(&stage),
          "stopped: the helper's job ended, the state says so");
    check(!keptResult.isNull() && stage.showsEnhanced() && maxDifference(stage.shown(), keptResult) == 0
              && maxDifference(stage.enhanced(), keptResult) == 0,
          "… the picture shown as it was: the earlier run's result, kept");
    stage.stop();
    check(stage.state() == EnhanceStage::State::Stopped, "stopping a stopped pass changes nothing");
    settings.strength = 60;
    stage.setSettings(settings);
    check(!stage.running(), "another Strength set: nothing runs");
    stage.run();
    check(stage.running(), "asked: the pass runs again");
    check(waitIdle(stage) && stage.state() == EnhanceStage::State::Done && stage.enhancedStrength() == 60,
          "… and finishes");
    qunsetenv("POSESTUDIO_ENHANCE_FAKE_STEP_MS");

    // The model's files not all there: it cannot run, and the download is what is wanted.
    writeModels(manifests, standard, false);
    service->refresh();
    settings.strength = 65; // (not the kept result's: that would be shown with no run)
    stage.setSettings(settings);
    stage.run();
    check(stage.state() == EnhanceStage::State::Unavailable && stage.wantsDownload() == QStringLiteral("test-model"),
          "a standard model not downloaded: unavailable, its download offered", stage.message());
    writeModels(manifests, standard, true);
    service->refresh();

    // No helper in this copy.
    qputenv("POSESTUDIO_ENHANCE_HELPER", QDir(root).filePath(QStringLiteral("no helper here.exe")).toUtf8());
    stage.run();
    check(stage.state() == EnhanceStage::State::Unavailable && stage.wantsDownload().isEmpty(),
          "a copy with no helper: unavailable, nothing to download", stage.message());
    qputenv("POSESTUDIO_ENHANCE_HELPER", QByteArray(POSESTUDIO_ENHANCE_FAKE_PATH));

    // A new render lets the result go.
    stage.clear();
    check(stage.state() == EnhanceStage::State::Idle && stage.shown().isNull() && stage.enhanced().isNull()
              && !stage.hasPicture(),
          "a new render: the picture and the result let go, idle");
}

/// THE CLOSE-UPS: a render handed over with a hand's mask; the hand's flesh is redrawn by its
/// close-up (the test helper, at the close-up's denoise) and nothing else is.
void checkCloseups() {
    section("the close-ups of hands and feet");
    EnhanceService* service = EnhanceService::existing();
    if (!check(service != nullptr, "the service is there")) {
        return;
    }
    qputenv("POSESTUDIO_ENHANCE_NO_KEEP", "1");
    const QImage render = testRender();
    // A left hand: a 20 x 20 square at (30, 20), wholly seen.
    RenderPart hand;
    hand.label = kRenderPartLeftHand;
    hand.x = 30;
    hand.y = 20;
    hand.width = 20;
    hand.height = 20;
    hand.mask.assign(400, 255);
    hand.pixels = 400;

    EnhanceStage stage;
    EnhanceSettings settings;
    settings.strength = 50;
    settings.closeups = false;
    stage.setSettings(settings);
    stage.setPicture(render, QImage(), {hand});
    check(stage.parts() == 1, "the render's hand is handed over");
    stage.run();
    check(waitIdle(stage) && stage.state() == EnhanceStage::State::Done && stage.closeupsMade() == 0,
          "close-ups off: the whole pass alone", stage.message());
    const QImage whole = stage.enhanced();

    settings.closeups = true;
    stage.setSettings(settings);
    check(!stage.running(), "close-ups turned on: nothing runs");
    stage.run();
    check(stage.running(), "asked: a run (the result kept was made without them)");
    bool sawCloseup = false;
    waitFor([&] {
        sawCloseup = sawCloseup || stage.closeupCount() > 0;
        return !stage.running();
    }, 30000);
    check(sawCloseup, "… which said it was making a close-up");
    check(stage.state() == EnhanceStage::State::Done && stage.closeupsMade() == 1, "the result is made with one close-up",
          QString::number(stage.closeupsMade()));
    {
        // (The test helper maps v to v (1 - d) + (255 - v) d: at the close-up's denoise of 0.5, every
        // channel to 127.5 — the whole pass's, at 0.6, is another value.)
        const QImage with = stage.enhanced().convertToFormat(QImage::Format_RGBA8888);
        const QImage without = whole.convertToFormat(QImage::Format_RGBA8888);
        int middleOff = 0;
        for (int c = 0; c < 3; ++c) {
            middleOff = std::max(middleOff, std::abs(static_cast<int>(with.constScanLine(30)[4 * 40 + c]) - 127));
        }
        check(middleOff <= 2, "the hand's flesh is the close-up's", QString::number(middleOff));
        int outside = 0;
        for (int y = 0; y < with.height(); ++y) {
            for (int x = 0; x < with.width(); ++x) {
                if (x >= 24 && x < 56 && y >= 14 && y < 46) {
                    continue; // (the hand and its feathered edge)
                }
                for (int c = 0; c < 4; ++c) {
                    outside = std::max(outside, std::abs(static_cast<int>(with.constScanLine(y)[4 * x + c])
                                                         - static_cast<int>(without.constScanLine(y)[4 * x + c])));
                }
            }
        }
        check(outside == 0, "nothing beyond it changed", QString::number(outside));
        bool alpha = true;
        for (int y = 0; y < with.height(); ++y) {
            for (int x = 0; x < with.width(); ++x) {
                alpha = alpha && with.constScanLine(y)[4 * x + 3] == render.constScanLine(y)[4 * x + 3];
            }
        }
        check(alpha, "the alpha is the render's");
    }
    check(stage.run() && !stage.running(), "asked again: the result with its close-up is kept");

    // A part of another picture's size is no part of this one.
    RenderPart wrong = hand;
    wrong.x = 90;
    stage.setPicture(render, QImage(), {wrong});
    check(stage.parts() == 0, "a mask beyond the picture is left out");

    // Stopped among the close-ups: the whole pass's picture is the result, without them.
    qputenv("POSESTUDIO_ENHANCE_FAKE_STEP_MS", "150");
    service->releaseCard(QStringLiteral("a slower helper"));
    stage.setPicture(render, QImage(), {hand});
    stage.run();
    const bool reached = waitFor([&] { return stage.closeupCount() > 0 || !stage.running(); }, 30000);
    check(reached && stage.closeupCount() > 0, "a slow run reaches its close-up");
    stage.stop();
    check(stage.state() == EnhanceStage::State::Stopped && stage.showsEnhanced() && stage.closeupsMade() == 0,
          "stopped there: the whole pass's picture shown, no close-up in it");
    check(stage.run() && stage.running(), "asked again: the close-ups are made (the result kept has none)");
    stage.stop();

    // Stopped among SEVERAL close-ups (2026-12-13): the picture kept has the first laid in and not
    // the second. It is the result of neither setting — with close-ups, or without — so either
    // runs again (it was kept as "made without close-ups", and shown as that with no run).
    RenderPart foot = hand;
    foot.label = kRenderPartLeftFoot;
    foot.x = 64;
    foot.y = 30;
    stage.setPicture(render, QImage(), {hand, foot});
    settings.closeups = true;
    stage.setSettings(settings);
    stage.run();
    const bool second = waitFor([&] { return stage.closeupIndex() == 2 || !stage.running(); }, 30000);
    check(second && stage.closeupIndex() == 2, "a slow run of two close-ups reaches its second");
    stage.stop();
    check(stage.state() == EnhanceStage::State::Stopped && stage.closeupsMade() == 1,
          "stopped there: the picture kept has one close-up of the two", QString::number(stage.closeupsMade()));
    settings.closeups = false;
    stage.setSettings(settings);
    check(stage.run() && stage.running(), "asked for the pass WITHOUT close-ups: it runs (the picture kept has one in it)");
    stage.stop();
    settings.closeups = true;
    stage.setSettings(settings);
    qunsetenv("POSESTUDIO_ENHANCE_FAKE_STEP_MS");
    service->releaseCard(QStringLiteral("back to the quick helper"));
    qunsetenv("POSESTUDIO_ENHANCE_NO_KEEP");
}

/// --keep: the exposure keep on two files, the enhanced one scaled to the render's size.
int keepFiles(const char* renderPath, const char* enhancedPath, const char* outPath, bool asFirst) {
    QImage render(QString::fromLocal8Bit(renderPath));
    QImage enhanced(QString::fromLocal8Bit(enhancedPath));
    if (render.isNull() || enhanced.isNull()) {
        std::fprintf(stderr, "cannot read %s\n", render.isNull() ? renderPath : enhancedPath);
        return 1;
    }
    render = render.convertToFormat(QImage::Format_RGBA8888);
    enhanced = enhanced.scaled(render.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                   .convertToFormat(QImage::Format_RGBA8888);
    enhance::ExposureKeepSettings settings;
    if (asFirst) {
        settings.moveTolerance = 0.0;
        settings.guideByRender = true;
    }
    enhance::keepExposure(render.constBits(), static_cast<std::size_t>(render.bytesPerLine()), enhanced.constBits(),
                          static_cast<std::size_t>(enhanced.bytesPerLine()), enhanced.bits(),
                          static_cast<std::size_t>(enhanced.bytesPerLine()), render.width(), render.height(), settings);
    if (!enhanced.save(QString::fromLocal8Bit(outPath))) {
        std::fprintf(stderr, "cannot write %s\n", outPath);
        return 1;
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {{"--keep", 3}}, kUsage); code >= 0) {
        return code;
    }
    QCoreApplication app(argc, argv);
    if (argc > 1 && std::string_view(argv[1]) == "--keep") {
        return keepFiles(argv[2], argv[3], argv[4], argc > 5 && std::string_view(argv[5]) == "first");
    }
    for (const char* lever : kLevers) {
        qunsetenv(lever);
    }
    checkExposureKeep();
    checkRenderParts();
    QTemporaryDir temp;
    if (check(temp.isValid(), "a folder of the run's own")) {
        checkStage(QDir(temp.path()).filePath(QStringLiteral("Stage Ünïcode")));
        checkCloseups();
    }
    // (The service and its helper go at aboutToQuit, as in the application.)
    QTimer::singleShot(0, &app, &QCoreApplication::quit);
    app.exec();
    return checktool::finish();
}
