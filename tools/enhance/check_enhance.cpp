// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_enhance.cpp
 * @brief PoseStudioEnhanceCheck (CTest `enhance-protocol-check`): the AI Enhance helper's
 *        protocol and the application's backend, against the test helper.
 *
 * The test helper (PoseStudioEnhanceFake, tools/enhance/fakehelper.cpp) is the real helper's
 * command loop with a stand-in that only alters the picture, so what is checked here is the real
 * protocol code on both sides. Two parts:
 *
 *  1. THE PROTOCOL, SPOKEN DIRECTLY: the helper started as a plain process and talked to line by
 *     line — `ready` first; a line that is no JSON, an object with no command, an unknown
 *     command, a command with bad fields, a `run` before a `load` are each answered by an
 *     `error` with its code AND the helper goes on; probe, load and run answered; the picture
 *     written at the run's size with the values the stand-in gives; `quit` ends it.
 *  2. THE BACKEND (LocalEnhanceBackend), selected by the lever POSESTUDIO_ENHANCE_HELPER: a job
 *     runs with its progress in order; the helper and its model are kept for the next job and a
 *     model is loaded again only when it changes; cancel ends a job with nothing said and the
 *     next job starts a new helper; a job started during another replaces it; a helper that
 *     CRASHES mid-run fails the job with a message quoting its log; a helper of another protocol
 *     version, one that never says `ready`, and a missing one are failures with their own
 *     messages; a bad request and a missing model fail the job and leave the helper running; an
 *     idle helper quits by itself.
 *
 * Paths with spaces and non-ASCII letters throughout (the user's model and render folders have
 * them). The stand-in's levers are set in this process's environment before a helper starts.
 */

#include "checktool.h"
#include "modelfile.h"
#include "checktool_qt.h"

#include "enhanceprotocol.h"
#include "localenhancebackend.h"
#include "testmodelfiles.h"

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>
#include <cstdlib>
#include <functional>
#include <string>

#ifndef POSESTUDIO_ENHANCE_FAKE_PATH
#error "POSESTUDIO_ENHANCE_FAKE_PATH names the test helper (cmake/Tools.cmake)"
#endif

namespace {

using checktool::check;
using checktool::note;
using checktool::section;
using nlohmann::json;
using pose::EnhanceJob;
using pose::LocalEnhanceBackend;

const char* const kUsage =
    "PoseStudioEnhanceCheck: the AI Enhance helper's protocol and the application's backend, against the\n"
    "test helper (PoseStudioEnhanceFake).\n"
    "\n"
    "  PoseStudioEnhanceCheck                 the checks\n"
    "  PoseStudioEnhanceCheck --run <helper> <diffusion model> <text encoder> <vae> <input.png> <output.png>\n"
    "                         [<denoise>] [<prompt>] [lora=<file>[@<weight>] ...]\n"
    "                                         one real pass through the application's backend (an empty\n"
    "                                         argument \"\" leaves a file out); prints its progress and time\n";

const char* const kFakeLevers[] = {
    "POSESTUDIO_ENHANCE_FAKE_STEP_MS",
    "POSESTUDIO_ENHANCE_FAKE_CRASH_AT",
    "POSESTUDIO_ENHANCE_FAKE_PROTOCOL",
    "POSESTUDIO_ENHANCE_FAKE_MUTE",
    "POSESTUDIO_ENHANCE_FAKE_PROBE_CRASH",
    "POSESTUDIO_ENHANCE_FAKE_PROBE_HANG",
};

QString fakePath() {
    return QStringLiteral(POSESTUDIO_ENHANCE_FAKE_PATH);
}

/// Runs the event loop until @p done says so, or @p ms have passed. Whether it said so.
bool waitFor(const std::function<bool()>& done, int ms) {
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        if (timer.elapsed() > ms) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(2);
    }
    return true;
}

/// The stand-in's pixel rule (fakehelper.cpp), for a channel value @p v at @p denoise.
int fakeValue(int v, double denoise) {
    return static_cast<int>(std::lround(v * (1.0 - denoise) + (255 - v) * denoise));
}

/// Whether the PNG at @p path is @p width × @p height with every pixel within 1 of @p expected.
bool pictureIs(const QString& path, int width, int height, QColor expected, QString* detail) {
    const QImage image(path);
    if (image.isNull()) {
        *detail = QStringLiteral("no picture at ") + path;
        return false;
    }
    if (image.width() != width || image.height() != height) {
        *detail = QStringLiteral("%1 x %2").arg(image.width()).arg(image.height());
        return false;
    }
    const QImage rgb = image.convertToFormat(QImage::Format_RGB888);
    for (int y = 0; y < rgb.height(); y += 7) {
        for (int x = 0; x < rgb.width(); x += 7) {
            const QColor c = rgb.pixelColor(x, y);
            if (std::abs(c.red() - expected.red()) > 1 || std::abs(c.green() - expected.green()) > 1
                || std::abs(c.blue() - expected.blue()) > 1) {
                *detail = QStringLiteral("(%1, %2): %3 %4 %5").arg(x).arg(y).arg(c.red()).arg(c.green()).arg(c.blue());
                return false;
            }
        }
    }
    *detail = QStringLiteral("%1 x %2").arg(width).arg(height);
    return true;
}

/// The test helper as a plain process, talked to a line at a time.
class RawHelper {
public:
    bool start() {
        m_process.setProgram(fakePath());
        m_process.start();
        return m_process.waitForStarted(10000);
    }
    void sendRaw(const QByteArray& line) { m_process.write(line); }
    void send(const json& command) { sendRaw(QByteArray::fromStdString(pose::enhance::toLine(command))); }
    /// The next event, or null after @p ms with none. A line that is no JSON comes as the string
    /// "<not JSON>".
    json next(int ms = 10000) {
        QElapsedTimer timer;
        timer.start();
        while (!m_process.canReadLine()) {
            const qint64 left = ms - timer.elapsed();
            if (left <= 0 || !m_process.waitForReadyRead(static_cast<int>(left))) {
                if (!m_process.canReadLine()) {
                    return json();
                }
            }
        }
        const std::string line = m_process.readLine().trimmed().toStdString();
        const json event = json::parse(line, nullptr, false);
        return event.is_discarded() ? json("<not JSON>") : event;
    }
    bool running() const { return m_process.state() != QProcess::NotRunning; }
    /// Closes its input and waits for it to end. Its exit code, or -1 when it did not end.
    int finish(int ms = 10000) {
        m_process.closeWriteChannel();
        if (!m_process.waitForFinished(ms)) {
            m_process.kill();
            m_process.waitForFinished(3000);
            return -1;
        }
        return m_process.exitStatus() == QProcess::NormalExit ? m_process.exitCode() : -1;
    }

private:
    QProcess m_process;
};

std::string eventName(const json& event) {
    return event.is_object() && event.contains("event") && event["event"].is_string() ? event["event"].get<std::string>()
                                                                                       : std::string("(none)");
}

std::string codeOf(const json& event) {
    return event.is_object() && event.contains("code") && event["code"].is_string() ? event["code"].get<std::string>()
                                                                                     : std::string("(none)");
}

/// A line naming what came, for a failed check.
QString said(const json& event) {
    return QString::fromStdString(event.is_null() ? std::string("nothing") : event.dump());
}

void checkSizes() {
    section("the size a picture is run at");
    using pose::enhance::generationSize;
    const auto big = generationSize(3000, 2000, 1048576);
    check(big.width == 1248 && big.height == 832, "a 3000 x 2000 picture runs at 1248 x 832 (1 megapixel, multiples of 16)",
          std::to_string(big.width) + " x " + std::to_string(big.height));
    const auto small = generationSize(1000, 700, 1048576);
    check(small.width == 992 && small.height == 688, "a picture under the limit is only brought to multiples of 16",
          std::to_string(small.width) + " x " + std::to_string(small.height));
    const auto tiny = generationSize(50, 20, 1048576);
    check(tiny.width == 64 && tiny.height == 64, "no side is under 64");
    const auto none = generationSize(0, 100, 1048576);
    check(none.width == 0 && none.height == 0, "no picture has no size");
}

/// THE SHAPES (engines/enhance/modelfile.h): what a model's and a LoRA's layers are, from their
/// tensors — every naming a LoRA's pair is filed under, the text encoder's layers left out.
void checkShapes() {
    section("the layers' shapes (what a LoRA is matched to a model by)");
    using pose::enhance::LayerShape;
    using pose::enhance::ModelFileInfo;
    using pose::enhance::TensorInfo;
    const auto shapesOf = [](const std::vector<TensorInfo>& tensors, bool* lora = nullptr) {
        ModelFileInfo info;
        pose::enhance::classifyTensors(tensors, info);
        if (lora != nullptr) {
            *lora = info.lora;
        }
        return info.shapes;
    };
    const auto text = [](const std::vector<LayerShape>& shapes) {
        std::string out;
        for (const LayerShape& s : shapes) {
            out += "(" + std::to_string(s[0]) + "," + std::to_string(s[1]) + ")";
        }
        return out.empty() ? std::string("none") : out;
    };
    bool lora = false;
    std::vector<LayerShape> shapes = shapesOf({{"lora_unet_a.lora_down.weight", {4, 32}},
                                               {"lora_unet_a.lora_up.weight", {96, 4}},
                                               {"lora_unet_a.alpha", {}}},
                                              &lora);
    check(lora && shapes == std::vector<LayerShape>{{96, 32}}, "a kohya pair: the up's outputs, the down's inputs", text(shapes));
    shapes = shapesOf({{"transformer.single_transformer_blocks.0.attn.to_out.lora_A.weight", {8, 64}},
                       {"transformer.single_transformer_blocks.0.attn.to_out.lora_B.weight", {32, 8}},
                       {"transformer.transformer_blocks.0.attn.to_q.lora_A.weight", {8, 32}},
                       {"transformer.transformer_blocks.0.attn.to_q.lora_B.weight", {32, 8}}});
    check(shapes == std::vector<LayerShape>{{32, 32}, {32, 64}}, "a diffusers pair (lora_A / lora_B): the same, distinct and sorted",
          text(shapes));
    shapes = shapesOf({{"lora_unet_b.lora_down.weight", {4, 320, 3, 3}}, {"lora_unet_b.lora_up.weight", {640, 4, 1, 1}}});
    check(shapes == std::vector<LayerShape>{{640, 320}}, "a convolution's pair: its outputs and inputs", text(shapes));
    shapes = shapesOf({{"lora_te1_text_model_encoder_layers_0_mlp_fc1.lora_down.weight", {4, 768}},
                       {"lora_te1_text_model_encoder_layers_0_mlp_fc1.lora_up.weight", {3072, 4}},
                       {"text_encoder.text_model.encoder.layers.0.self_attn.q_proj.lora_A.weight", {4, 768}},
                       {"text_encoder.text_model.encoder.layers.0.self_attn.q_proj.lora_B.weight", {768, 4}},
                       {"lora_unet_c.lora_down.weight", {4, 16}},
                       {"lora_unet_c.lora_up.weight", {48, 4}}});
    check(shapes == std::vector<LayerShape>{{48, 16}}, "the text encoder's layers are left out (they are no diffusion layer)",
          text(shapes));
    shapes = shapesOf({{"diffusion_model.d.diff", {16, 8}}, {"lora_unet_e.lora_down.weight", {4, 8}}, {"lora_unet_e.lora_up.weight", {24, 4}}});
    check(shapes == std::vector<LayerShape>{{16, 8}, {24, 8}}, "a full difference (.diff) is a layer of its own size", text(shapes));
    shapes = shapesOf({{"lora_unet_f.lokr_w1", {4, 4}}, {"lora_unet_f.lokr_w2", {8, 8}}}, &lora);
    check(lora && shapes.empty(), "a product kind (LoKr): a LoRA, whose layers are not known", text(shapes));
    shapes = shapesOf({{"model.diffusion_model.input_blocks.1.0.weight", {640, 320, 3, 3}},
                       {"model.diffusion_model.out.2.bias", {4}},
                       {"first_stage_model.decoder.conv_in.weight", {512, 4, 3, 3}},
                       {"conditioner.embedders.0.transformer.text_model.encoder.layers.0.mlp.fc1.weight", {3072, 768}}},
                      &lora);
    check(!lora && shapes == std::vector<LayerShape>{{640, 320}}, "a whole checkpoint: its diffusion layers alone", text(shapes));
    // The dotted naming (diffusers' older attention processors): told as a LoRA by the same
    // markers its pairs are matched by.
    shapes = shapesOf({{"unet.down_blocks.0.attentions.0.to_q_lora.down.weight", {4, 320}},
                       {"unet.down_blocks.0.attentions.0.to_q_lora.up.weight", {320, 4}},
                       {"unet.mid_block.attentions.0.proj.lora.down.weight", {4, 1280}},
                       {"unet.mid_block.attentions.0.proj.lora.up.weight", {640, 4}}},
                      &lora);
    check(lora && shapes == std::vector<LayerShape>{{320, 320}, {640, 1280}},
          "the dotted naming (lora.down / lora.up) is a LoRA with its layers", text(shapes));
    // More layers than the list's limit, of a few sizes: the limit is on the DISTINCT sizes, so
    // the size of the last layers is there too.
    std::vector<TensorInfo> many;
    for (int i = 0; i < 9000; ++i) {
        many.push_back({"model.diffusion_model.blocks." + std::to_string(i) + ".weight", {64, 32}});
    }
    many.push_back({"model.diffusion_model.out.weight", {7, 5}});
    shapes = shapesOf(many, &lora);
    check(!lora && shapes == std::vector<LayerShape>{{7, 5}, {64, 32}},
          "a model of more layers than the list's limit keeps the sizes of its last layers", text(shapes));
}

/// `probe` on each kind of file: what it says of a whole checkpoint, and that a part of a model
/// alone, a damaged file and no model file at all are errors that name what they are.
void probeChecks(RawHelper& helper, const QString& folder) {
    const auto write = [&folder](const char* name, auto writer, const std::vector<std::string>& names) {
        const QString path = QDir(folder).filePath(QString::fromLatin1(name));
        writer(path.toStdWString(), names);
        return path.toStdString();
    };
    const auto safetensors = [](const std::filesystem::path& p, const std::vector<std::string>& n) {
        return testmodels::writeSafetensors(p, n);
    };
    const auto gguf = [](const std::filesystem::path& p, const std::vector<std::string>& n) { return testmodels::writeGguf(p, n); };
    int id = 100;
    const auto probe = [&](const std::string& file) {
        helper.send({{"cmd", "probe"}, {"id", ++id}, {"file", file}});
        return helper.next();
    };
    json event = probe(write("checkpoint.safetensors", safetensors, testmodels::wholeCheckpoint()));
    check(eventName(event) == "probed" && event.value("complete", false) && event.value("format", std::string()) == "safetensors",
          "probe of a whole checkpoint (safetensors): complete", said(event));
    event = probe(write("text encoder.safetensors", safetensors, testmodels::textEncoderAlone()));
    check(codeOf(event) == pose::enhance::kErrorLoadFailed && event.value("message", std::string()).find("a text encoder") == 0,
          "probe of a text encoder alone: no model, it says what it is", said(event));
    event = probe(write("vae.safetensors", safetensors, testmodels::vaeAlone()));
    check(codeOf(event) == pose::enhance::kErrorLoadFailed && event.value("message", std::string()).find("a VAE") == 0,
          "probe of a VAE alone: no model", said(event));
    event = probe(write("style lora.safetensors", safetensors, testmodels::lora()));
    check(eventName(event) == "probed" && event.value("kind", std::string()) == pose::enhance::kKindLora
              && event.value("family", std::string("?")).empty() && event["shapes"].is_array() && event["shapes"].empty(),
          "probe of a LoRA whose tensors have no layer's shape: probed as a LoRA, no family, no shapes", said(event));
    // A LoRA for a model of width 32, and that model, both with shapes.
    const QString shapedLora = QDir(folder).filePath(QStringLiteral("shaped lora.safetensors"));
    testmodels::writeSafetensorsShaped(shapedLora.toStdWString(), testmodels::shapedLora(32));
    event = probe(shapedLora.toStdString());
    check(eventName(event) == "probed" && event.value("kind", std::string()) == pose::enhance::kKindLora
              && event["shapes"] == json::array({json::array({32, 32}), json::array({64, 32}), json::array({96, 32})}),
          "probe of a LoRA: probed as one, with the layers it changes (outputs, inputs), sorted, the alphas no layer",
          said(event));
    const QString shapedModel = QDir(folder).filePath(QStringLiteral("shaped model.gguf"));
    testmodels::writeGgufShaped(shapedModel.toStdWString(), testmodels::shapedModel(32), "flux");
    event = probe(shapedModel.toStdString());
    check(eventName(event) == "probed" && event.value("kind", std::string()) == pose::enhance::kKindModel
              && event.value("family", std::string()) == "fake"
              && event["shapes"] == json::array({json::array({32, 32}), json::array({64, 32}), json::array({96, 32})}),
          "probe of a model (GGUF): probed as a model, with its layers' shapes in safetensors' order, the 1-D one none",
          said(event));
    event = probe(write("vae.gguf", gguf, testmodels::vaeAlone()));
    check(codeOf(event) == pose::enhance::kErrorLoadFailed, "probe of a GGUF VAE: no model", said(event));
    const QString text = QDir(folder).filePath(QStringLiteral("notes.safetensors"));
    checktool::writeFile(text, QByteArrayLiteral("these are not tensors"));
    event = probe(text.toStdString());
    check(codeOf(event) == pose::enhance::kErrorLoadFailed, "probe of a file that is no model file: an error", said(event));
    // A GGUF cut short in its tensor table.
    const QString whole = QDir(folder).filePath(QStringLiteral("whole.gguf"));
    testmodels::writeGguf(whole.toStdWString(), testmodels::diffusionOnly());
    QByteArray bytes = checktool::readFile(whole);
    const QString cut = QDir(folder).filePath(QStringLiteral("cut.gguf"));
    checktool::writeFile(cut, bytes.left(bytes.size() / 2));
    event = probe(cut.toStdString());
    check(codeOf(event) == pose::enhance::kErrorLoadFailed && event.value("message", std::string()).find("GGUF") != std::string::npos,
          "probe of a GGUF cut short: a damaged header", said(event));
    event = probe(QDir(folder).filePath(QStringLiteral("absent.gguf")).toStdString());
    check(codeOf(event) == pose::enhance::kErrorLoadFailed, "probe of a file that is not there: an error", said(event));
}

void checkProtocol(const QString& folder, const QString& input, const QString& model) {
    section("the protocol, spoken directly");
    RawHelper helper;
    if (!check(helper.start(), "the test helper starts")) {
        return;
    }
    json event = helper.next();
    check(eventName(event) == "ready" && event.value("protocol", 0) == pose::enhance::kProtocolVersion,
          "its first line is ready, with this protocol's version", said(event));

    helper.sendRaw("hello helper\n");
    event = helper.next();
    check(eventName(event) == "error" && codeOf(event) == pose::enhance::kErrorBadJson && event["id"].is_null(),
          "a line that is no JSON: an error, bad-json", said(event));

    helper.sendRaw("[1, 2, 3]\n");
    event = helper.next();
    check(codeOf(event) == pose::enhance::kErrorBadJson, "JSON that is no object: bad-json", said(event));

    helper.send({{"id", 3}});
    event = helper.next();
    check(codeOf(event) == pose::enhance::kErrorBadCommand && event.value("id", 0) == 3,
          "an object with no command: bad-command, with the line's id", said(event));

    helper.send({{"cmd", "frobnicate"}, {"id", 4}});
    event = helper.next();
    check(codeOf(event) == pose::enhance::kErrorBadCommand && event.value("id", 0) == 4, "an unknown command: bad-command",
          said(event));

    helper.send({{"cmd", "run"}, {"id", 5}, {"input", input.toStdString()}, {"output", "x.png"}});
    event = helper.next();
    check(codeOf(event) == pose::enhance::kErrorNotLoaded, "a run before a load: not-loaded", said(event));

    helper.send({{"cmd", "load"}, {"id", 6}, {"files", json::object()}});
    event = helper.next();
    check(codeOf(event) == pose::enhance::kErrorBadRequest, "a load naming no model: bad-request", said(event));

    helper.send({{"cmd", "load"}, {"id", 7}, {"files", {{"diffusion", QDir(folder).filePath("no such model.gguf").toStdString()}}}});
    event = helper.next();
    check(codeOf(event) == pose::enhance::kErrorLoadFailed, "a load of a file that is not there: load-failed", said(event));

    helper.send({{"cmd", "probe"}, {"id", 8}, {"file", model.toStdString()}});
    event = helper.next();
    check(eventName(event) == "probed" && event.value("family", std::string()) == "fake" && event.value("id", 0) == 8
              && event.value("complete", true) == false && event.value("format", std::string()) == "gguf"
              && event.value("architecture", std::string()) == "flux" && event.value("tensors", 0) == 2,
          "probe of a diffusion model alone (GGUF): probed, its family, not complete, its header read", said(event));
    probeChecks(helper, folder);

    // A model file with a text encoder beside it is a diffusion model alone; one with none is a
    // whole checkpoint, which the runtime reads every part of (helperloop.h's modelFileOption —
    // the stand-in keeps the runtime's rule: handed over as a diffusion model alone, a file with no
    // text encoder is refused, "a checkpoint or text encoder path is required").
    helper.send({{"cmd", "load"}, {"id", 30},
                 {"files", {{"diffusion", model.toStdString()}, {"textEncoder", model.toStdString()}}}});
    event = helper.next();
    check(eventName(event) == "loaded" && event.value("id", 0) == 30,
          "load of a diffusion model with a text encoder beside it: loaded", said(event));

    helper.send({{"cmd", "load"}, {"id", 9}, {"files", {{"diffusion", model.toStdString()}}}});
    event = helper.next();
    check(eventName(event) == "loaded" && event.value("id", 0) == 9,
          "load of a model file with no text encoder (a whole checkpoint): loaded", said(event));

    helper.send({{"cmd", "run"}, {"id", 10}, {"input", input.toStdString()}, {"output", "x.png"}, {"denoise", 2.0}});
    event = helper.next();
    check(codeOf(event) == pose::enhance::kErrorBadRequest, "a run with a denoise of 2: bad-request", said(event));

    helper.send({{"cmd", "run"}, {"id", 11}, {"input", QDir(folder).filePath("missing.png").toStdString()}, {"output", "x.png"}});
    event = helper.next();
    check(codeOf(event) == pose::enhance::kErrorInput, "a run of a picture that is not there: input", said(event));

    const QString output = QDir(folder).filePath(QStringLiteral("raw result.png"));
    pose::enhance::RunRequest request;
    request.input = input.toUtf8().toStdString();
    request.output = output.toUtf8().toStdString();
    request.denoise = 0.6;
    request.steps = 8;
    json run = pose::enhance::toJson(request);
    run["cmd"] = "run";
    run["id"] = 12;
    helper.send(run);
    int progresses = 0;
    bool inOrder = true;
    for (event = helper.next(); eventName(event) == "progress"; event = helper.next()) {
        inOrder = inOrder && event.value("step", -1) == progresses && event.value("steps", 0) == 5
                  && event.value("id", 0) == 12 && event.value("stage", std::string()) == "sampling";
        ++progresses;
    }
    check(progresses == 6 && inOrder, "a run at denoise 0.6 of 8 steps: progress 0 to 5 of 5, in order (as the runtime reports it)",
          std::to_string(progresses) + " progress events");
    check(eventName(event) == "done" && event.value("id", 0) == 12 && event.value("width", 0) == 1248
              && event.value("height", 0) == 832,
          "then done, at the run's size", said(event));
    QString detail;
    check(pictureIs(output, 1248, 832, QColor(fakeValue(200, 0.6), fakeValue(100, 0.6), fakeValue(50, 0.6)), &detail),
          "the picture is written at that size, as the stand-in makes it (through a non-ASCII folder)", detail);

    // LORAS: a run names them, the helper refuses a missing one and a malformed list, and the
    // stand-in raises every value by 20 x the sum of their weights (fakehelper.cpp) — what says that
    // they arrived, at their weights.
    const QString lora = QDir(folder).filePath(QStringLiteral("style lora.safetensors"));
    const auto withLoras = [&](int id, const json& loras, const QString& out) {
        json command = pose::enhance::toJson(request);
        command["cmd"] = "run";
        command["id"] = id;
        command["output"] = out.toUtf8().toStdString();
        command["loras"] = loras;
        helper.send(command);
    };
    withLoras(40, json::array({{{"path", QDir(folder).filePath("no such lora.safetensors").toUtf8().toStdString()}, {"weight", 1.0}}}),
              output);
    event = helper.next();
    check(codeOf(event) == pose::enhance::kErrorLora && event.value("id", 0) == 40, "a run naming a LoRA that is not there: lora",
          said(event));
    withLoras(41, json("not a list"), output);
    event = helper.next();
    check(codeOf(event) == pose::enhance::kErrorBadRequest, "a run whose \"loras\" is no list: bad-request", said(event));
    withLoras(42, json::array({{{"path", lora.toUtf8().toStdString()}, {"weight", 5.0}}}), output);
    event = helper.next();
    check(codeOf(event) == pose::enhance::kErrorBadRequest, "a LoRA at a weight of 5: bad-request", said(event));
    withLoras(43, json::array({{{"weight", 1.0}}}), output);
    event = helper.next();
    check(codeOf(event) == pose::enhance::kErrorBadRequest, "a LoRA with no path: bad-request", said(event));
    json nine = json::array();
    for (int i = 0; i < 9; ++i) {
        nine.push_back({{"path", lora.toUtf8().toStdString()}, {"weight", 0.1}});
    }
    withLoras(44, nine, output);
    event = helper.next();
    check(codeOf(event) == pose::enhance::kErrorBadRequest, "nine LoRAs in one run: bad-request", said(event));

    const QString loraOutput = QDir(folder).filePath(QStringLiteral("lora result.png"));
    const QString shapedLora = QDir(folder).filePath(QStringLiteral("shaped lora.safetensors"));  // (probeChecks wrote it)
    pose::enhance::RunRequest twoLoras = request;
    twoLoras.output = loraOutput.toUtf8().toStdString();
    twoLoras.loras = {{lora.toUtf8().toStdString(), 0.5}, {shapedLora.toUtf8().toStdString(), 0.25}};
    json loraRun = pose::enhance::toJson(twoLoras);
    check(loraRun["loras"].size() == 2 && loraRun["loras"][1].value("weight", 0.0) == 0.25,
          "a request's LoRAs are written with their paths and weights", said(loraRun["loras"]));
    pose::enhance::RunRequest readBack;
    std::string readError;
    check(pose::enhance::fromJson(loraRun, readBack, readError) && readBack.loras.size() == 2
              && readBack.loras[0].path == twoLoras.loras[0].path && readBack.loras[1].weight == 0.25,
          "… and read back as they were written", readError);
    loraRun["cmd"] = "run";
    loraRun["id"] = 45;
    helper.send(loraRun);
    for (event = helper.next(); eventName(event) == "progress"; event = helper.next()) {
    }
    check(eventName(event) == "done" && event.value("id", 0) == 45, "a run with two LoRAs: done", said(event));
    const auto lifted = [](int v) { return std::clamp(fakeValue(v, 0.6) + 15, 0, 255); };
    check(pictureIs(loraOutput, 1248, 832, QColor(lifted(200), lifted(100), lifted(50)), &detail),
          "… its picture raised by 20 x (0.5 + 0.25): both LoRAs arrived, at their weights", detail);

    check(helper.running(), "after every error the helper is still running");
    helper.send({{"cmd", "quit"}});
    check(helper.finish() == 0, "quit ends it, with exit code 0");
}

/// What a backend has said, counted.
struct Heard {
    int finished = 0;
    int failed = 0;
    int progress = 0;
    int lastStep = -1;
    int lastSteps = 0;
    bool progressInOrder = true;
    QString message;
    QString output;
    int width = 0;
    int height = 0;

    void reset() { *this = Heard(); }
    bool ended() const { return finished + failed > 0; }
};

void listen(LocalEnhanceBackend& backend, Heard& heard) {
    QObject::connect(&backend, &LocalEnhanceBackend::progress, [&heard](const QString&, int step, int steps) {
        heard.progressInOrder = heard.progressInOrder && step == heard.lastStep + 1;
        heard.lastStep = step;
        heard.lastSteps = steps;
        ++heard.progress;
    });
    QObject::connect(&backend, &LocalEnhanceBackend::finished,
                     [&heard](const QString& output, int width, int height, double) {
                         ++heard.finished;
                         heard.output = output;
                         heard.width = width;
                         heard.height = height;
                     });
    QObject::connect(&backend, &LocalEnhanceBackend::failed, [&heard](const QString& message) {
        ++heard.failed;
        heard.message = message;
    });
}

void checkBackend(const QString& folder, const QString& input, const QString& model, const QString& model2) {
    section("the backend");
    qputenv("POSESTUDIO_ENHANCE_HELPER", fakePath().toUtf8());
    check(LocalEnhanceBackend::helperPath() == fakePath() && LocalEnhanceBackend::present(),
          "POSESTUDIO_ENHANCE_HELPER selects the helper");

    LocalEnhanceBackend backend;
    Heard heard;
    listen(backend, heard);

    EnhanceJob job;
    job.model.diffusion = model;
    job.input = input;
    job.output = QDir(folder).filePath(QStringLiteral("backend result.png"));
    job.denoise = 0.5;
    job.steps = 8;

    // A job, then another with the same model, then one with another model.
    backend.start(job);
    check(backend.busy() && !heard.ended(), "start: busy, and nothing said from inside start()");
    waitFor([&] { return heard.ended(); }, 20000);
    QString detail;
    check(heard.finished == 1 && heard.failed == 0, "the job finishes", heard.message);
    check(heard.progress == 6 && heard.progressInOrder && heard.lastSteps == 5, "its progress came in order: 0 to 5 of 5",
          QString::number(heard.progress));
    check(heard.output == job.output && heard.width == 1248 && heard.height == 832, "finished names the output and its size");
    check(pictureIs(job.output, 1248, 832, QColor(fakeValue(200, 0.5), fakeValue(100, 0.5), fakeValue(50, 0.5)), &detail),
          "the output is the stand-in's picture", detail);
    check(!backend.busy() && backend.helperProcessId() != 0, "after it: not busy, the helper still running");
    const qint64 firstHelper = backend.helperProcessId();

    heard.reset();
    backend.start(job);
    waitFor([&] { return heard.ended(); }, 20000);
    check(heard.finished == 1 && backend.helperProcessId() == firstHelper && backend.modelLoads() == 1,
          "a second job with the same model: the same helper, no second load", QString::number(backend.modelLoads()));

    heard.reset();
    EnhanceJob other = job;
    other.model.diffusion = model2;
    backend.start(other);
    waitFor([&] { return heard.ended(); }, 20000);
    check(heard.finished == 1 && backend.helperProcessId() == firstHelper && backend.modelLoads() == 2,
          "a job with another model: the same helper, the model loaded again", QString::number(backend.modelLoads()));

    // A bad request and a missing model fail the job and leave the helper running.
    heard.reset();
    EnhanceJob bad = job;
    bad.denoise = 0.0;
    backend.start(bad);
    waitFor([&] { return heard.ended(); }, 20000);
    check(heard.failed == 1 && heard.message.contains(QStringLiteral("denoise")),
          "a job with a denoise of 0 fails with the helper's reason", heard.message);
    check(backend.helperProcessId() == firstHelper, "and the helper goes on");

    heard.reset();
    EnhanceJob missing = job;
    missing.model.diffusion = QDir(folder).filePath(QStringLiteral("gone.gguf"));
    backend.start(missing);
    waitFor([&] { return heard.ended(); }, 20000);
    check(heard.failed == 1 && heard.message.contains(QStringLiteral("gone.gguf")),
          "a job whose model is not there fails, naming it", heard.message);
    heard.reset();
    backend.start(job);
    waitFor([&] { return heard.ended(); }, 20000);
    check(heard.finished == 1 && backend.helperProcessId() == firstHelper,
          "the next job loads its model and finishes, in the same helper", heard.message);

    // Cancel: nothing said, the helper killed, the next job starts a new one.
    backend.shutDown();
    qputenv("POSESTUDIO_ENHANCE_FAKE_STEP_MS", "250");
    heard.reset();
    const int startsBefore = backend.helperStarts();
    QFile::remove(job.output);
    backend.start(job);
    waitFor([&] { return heard.progress > 1; }, 20000);
    backend.cancel();
    check(!backend.busy() && backend.helperProcessId() == 0, "cancel mid-run: not busy, no helper running");
    waitFor([&] { return heard.ended(); }, 1500);
    check(!heard.ended() && !QFile::exists(job.output), "and nothing is said of it, no picture written");
    qunsetenv("POSESTUDIO_ENHANCE_FAKE_STEP_MS");
    heard.reset();
    backend.start(job);
    waitFor([&] { return heard.ended(); }, 20000);
    check(heard.finished == 1 && backend.helperStarts() == startsBefore + 2, "the next job starts a new helper and finishes",
          QString::number(backend.helperStarts() - startsBefore));

    // A job started during another replaces it.
    backend.shutDown();
    qputenv("POSESTUDIO_ENHANCE_FAKE_STEP_MS", "120");
    heard.reset();
    backend.start(job);
    waitFor([&] { return heard.progress > 1; }, 20000);
    EnhanceJob second = job;
    second.output = QDir(folder).filePath(QStringLiteral("second result.png"));
    backend.start(second);
    waitFor([&] { return heard.ended(); }, 20000);
    waitFor([] { return false; }, 300);
    check(heard.finished == 1 && heard.failed == 0 && heard.output == second.output,
          "a job started during another: the first ends unsaid, the second finishes", heard.output);
    qunsetenv("POSESTUDIO_ENHANCE_FAKE_STEP_MS");

    // A helper that crashes mid-run.
    backend.shutDown();
    qputenv("POSESTUDIO_ENHANCE_FAKE_CRASH_AT", "2");
    heard.reset();
    backend.start(job);
    const bool ended = waitFor([&] { return heard.ended(); }, 20000);
    check(ended && heard.failed == 1 && heard.finished == 0, "a helper that aborts mid-run fails the job (no hang)");
    check(heard.message.contains(QStringLiteral("stopped in the middle")) && heard.message.contains(QStringLiteral("aborting at step 2")),
          "the message says it stopped, and quotes its last log line", heard.message);
    check(!backend.busy() && backend.helperProcessId() == 0, "after it: not busy, no helper");
    qunsetenv("POSESTUDIO_ENHANCE_FAKE_CRASH_AT");
    heard.reset();
    backend.start(job);
    waitFor([&] { return heard.ended(); }, 20000);
    check(heard.finished == 1, "the next job starts a new helper and finishes", heard.message);

    // A helper of another protocol version.
    backend.shutDown();
    qputenv("POSESTUDIO_ENHANCE_FAKE_PROTOCOL", "99");
    heard.reset();
    backend.start(job);
    waitFor([&] { return heard.ended(); }, 20000);
    check(heard.failed == 1 && heard.message.contains(QStringLiteral("protocol")) && backend.helperProcessId() == 0,
          "a helper of another protocol version: the job fails, the helper is ended", heard.message);
    qunsetenv("POSESTUDIO_ENHANCE_FAKE_PROTOCOL");

    // A helper that never says ready.
    qputenv("POSESTUDIO_ENHANCE_FAKE_MUTE", "1");
    backend.setStartTimeoutMs(500);
    heard.reset();
    backend.start(job);
    waitFor([&] { return heard.ended(); }, 20000);
    check(heard.failed == 1 && heard.message.contains(QStringLiteral("did not start")) && backend.helperProcessId() == 0,
          "a helper that never says ready: the job fails after the start timeout", heard.message);
    qunsetenv("POSESTUDIO_ENHANCE_FAKE_MUTE");
    backend.setStartTimeoutMs(60000);

    // No helper at all.
    qputenv("POSESTUDIO_ENHANCE_HELPER", QDir(folder).filePath(QStringLiteral("no helper here.exe")).toUtf8());
    heard.reset();
    backend.start(job);
    check(!heard.ended(), "a missing helper: nothing said from inside start()");
    waitFor([&] { return heard.ended(); }, 5000);
    check(heard.failed == 1 && heard.message.contains(QStringLiteral("no AI Enhance engine")) && !backend.busy(),
          "then the job fails: this copy has no engine", heard.message);
    qputenv("POSESTUDIO_ENHANCE_HELPER", fakePath().toUtf8());

    // A helper that is there and WILL NOT START (2026-12-13: a file that is no program — a damaged
    // one, one another program has blocked). The operating system refuses it inside the start
    // itself; the job's failure is said once, from the event loop, and nothing waits on for a
    // helper that never was (it was said from inside start(), and a second time when the start
    // timeout ran out).
    {
        // (The stand-in helper's own first bytes: a program's headers with no program behind them,
        // refused at once. A file of plain text is taken for a 16-bit program on Windows, and
        // refusing THAT took the system minutes when the check was run by CTest.)
        const QString notAProgram = QDir(folder).filePath(QStringLiteral("not a program.exe"));
        checktool::writeFile(notAProgram, checktool::readFile(fakePath()).left(1024));
        qputenv("POSESTUDIO_ENHANCE_HELPER", notAProgram.toUtf8());
        backend.setStartTimeoutMs(400);
        heard.reset();
        backend.start(job);
        check(!heard.ended(), "a helper that will not start: nothing said from inside start()");
        waitFor([&] { return heard.ended(); }, 5000);
        check(heard.failed == 1 && heard.message.contains(QStringLiteral("could not be started")) && !backend.busy(),
              "then the job fails, saying it could not be started", heard.message);
        waitFor([] { return false; }, 900); // (past the start timeout)
        check(heard.failed == 1, "and it is said once: no second failure when the start timeout runs out",
              QString::number(heard.failed));
        backend.setStartTimeoutMs(60000);
        qputenv("POSESTUDIO_ENHANCE_HELPER", fakePath().toUtf8());
    }

    // An idle helper quits by itself.
    backend.setIdleQuitMs(150);
    heard.reset();
    backend.start(job);
    waitFor([&] { return heard.ended(); }, 20000);
    check(heard.finished == 1, "a job with a short idle time finishes");
    check(waitFor([&] { return backend.helperProcessId() == 0; }, 5000), "then the idle helper quits by itself");
    heard.reset();
    backend.start(job);
    waitFor([&] { return heard.ended(); }, 20000);
    check(heard.finished == 1, "and the next job starts it again");
    backend.setIdleQuitMs(5 * 60 * 1000);
}

/// `--run`: one pass with the real helper, through LocalEnhanceBackend — not a check; it prints.
int runOnce(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    qputenv("POSESTUDIO_ENHANCE_HELPER", QByteArray(argv[2]));
    EnhanceJob job;
    job.model.diffusion = QString::fromLocal8Bit(argv[3]);
    job.model.textEncoder = QString::fromLocal8Bit(argv[4]);
    job.model.vae = QString::fromLocal8Bit(argv[5]);
    job.input = QString::fromLocal8Bit(argv[6]);
    job.output = QString::fromLocal8Bit(argv[7]);
    // (After those: [denoise] [prompt], and any number of lora=<file>[@<weight>] anywhere among them.)
    // (again=<output>: once the pass has finished, the same pass WITHOUT the LoRAs on the same
    // helper — whether a run after a LoRA run is the model as it was.)
    QStringList rest;
    QStringList again;
    for (int i = 8; i < argc; ++i) {
        const QString word = QString::fromLocal8Bit(argv[i]);
        if (word.startsWith(QLatin1String("again="))) {
            again << word.mid(6);
        } else if (word.startsWith(QLatin1String("lora="))) {
            QString path = word.mid(5);
            double weight = 1.0;
            const qsizetype at = path.lastIndexOf(QLatin1Char('@'));
            if (at > 0) {
                bool ok = false;
                const double said = path.mid(at + 1).toDouble(&ok);
                if (ok) {
                    weight = said;
                    path.truncate(at);
                }
            }
            job.loras.push_back({path, weight});
            std::printf("with the LoRA %s at %.2f\n", path.toUtf8().constData(), weight);
        } else {
            rest << word;
        }
    }
    job.denoise = rest.size() > 0 ? rest.at(0).toDouble() : 0.6;
    job.prompt = rest.size() > 1 ? rest.at(1)
                                 : QStringLiteral("Make this 3D render a hyperrealistic photograph of the same person and scene.");
    LocalEnhanceBackend backend;
    QElapsedTimer timer;
    timer.start();
    bool ended = false;
    int code = 0;
    QObject::connect(&backend, &LocalEnhanceBackend::progress, [&timer](const QString& stage, int step, int steps) {
        std::printf("%7.2f s  %s %d / %d\n", timer.elapsed() / 1000.0, stage.toUtf8().constData(), step, steps);
    });
    QObject::connect(&backend, &LocalEnhanceBackend::finished, [&](const QString& output, int width, int height, double seconds) {
        std::printf("%7.2f s  done: %s, %d x %d (the helper says %.2f s)\n", timer.elapsed() / 1000.0,
                    output.toUtf8().constData(), width, height, seconds);
        if (!again.isEmpty()) {
            // (Started from the event loop: the backend says nothing from inside a call.)
            EnhanceJob next = job;
            next.loras.clear();
            next.output = again.takeFirst();
            std::printf("again, without the LoRAs: %s\n", next.output.toUtf8().constData());
            QTimer::singleShot(0, &backend, [&backend, next] { backend.start(next); });
            return;
        }
        ended = true;
    });
    QObject::connect(&backend, &LocalEnhanceBackend::failed, [&](const QString& message) {
        std::printf("%7.2f s  FAILED: %s\n", timer.elapsed() / 1000.0, message.toUtf8().constData());
        ended = true;
        code = 1;
    });
    backend.start(job);
    waitFor([&] { return ended; }, 30 * 60 * 1000);
    std::fflush(stdout);
    return ended ? code : 1;
}

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {{"--run", 6}}, kUsage); code >= 0) {
        return code;
    }
    if (argc > 1 && std::string(argv[1]) == "--run") {
        return runOnce(argc, argv);
    }
    QCoreApplication app(argc, argv);
    for (const char* lever : kFakeLevers) {
        checktool::unsetEnvironment(lever);
    }
    checktool::unsetEnvironment("POSESTUDIO_ENHANCE_HELPER");

    QTemporaryDir temp;
    if (!check(temp.isValid(), "a folder of the run's own")) {
        return checktool::finish();
    }
    // (Spaces and non-ASCII letters in the path, as in a user's folders.)
    const QString folder = QDir(temp.path()).filePath(QStringLiteral("Render Ünïcode Ω"));
    QDir().mkpath(folder);
    const QString input = QDir(folder).filePath(QStringLiteral("render 1.png"));
    QImage picture(3000, 2000, QImage::Format_RGB888);
    picture.fill(QColor(200, 100, 50));
    check(picture.save(input), "the test render can be written");
    const QString model = QDir(folder).filePath(QStringLiteral("model a.gguf"));
    const QString model2 = QDir(folder).filePath(QStringLiteral("model b.gguf"));
    check(testmodels::writeGguf(model.toStdWString(), testmodels::diffusionOnly(), "flux"), "a test model can be written");
    check(testmodels::writeSafetensors(model2.toStdWString(), testmodels::wholeCheckpoint()), "a second test model can be written");
    note("test helper: %s", fakePath().toUtf8().constData());

    checkSizes();
    checkShapes();
    checkProtocol(folder, input, model);
    checkBackend(folder, input, model, model2);
    return checktool::finish();
}
