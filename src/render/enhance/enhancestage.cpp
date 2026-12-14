// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file enhancestage.cpp
 * @brief One render's AI Enhance pass (enhancestage.h): the run, the result brought to the
 *        render's size and tone, and the picture shown.
 */

#include "enhancestage.h"

#include "enhanceservice.h"
#include "exposurekeep.h"
#include "parallelfor.h"

#include <QColor>
#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <vector>

namespace pose {

namespace {

/// What a transparent render's empty parts are given before the pass sees it: the viewport's
/// grey (rendering/viewportcolors.h's kViewportGreyLinear as it is displayed, #3E4042).
const QColor kFlattenColor(0x3E, 0x40, 0x42);

/// THE PICTURES HANDED TO THE HELPER ARE WRITTEN FAST, NOT SMALL: they live for one run in a
/// temporary folder on this machine, and at Qt's default compression a 4K render took three
/// quarters of a second of the GUI thread to write (measured: 751 ms, and 180 at this quality, at
/// which Qt's PNG writer does not compress at all). The helper reads either alike.
constexpr int kHandoffPngQuality = 100;

/// Gives @p picture (RGBA8888, opaque: the pass's picture of the FLATTENED render) the alpha of
/// @p render (RGBA8888, straight alpha, the same size). Where the render is covered in part — the
/// antialiased outline of a transparent render — the pass's pixel is a picture of the scene MIXED
/// WITH THE FLATTEN COLOR, which must not stay in a straight-alpha color (the outline would carry
/// a dark grey line wherever the picture is laid over something lighter): such a pixel is the
/// render's own color with the CHANGE the pass made there, pass − @p flattened (what the pass
/// was given: RGBX8888, the same size). (Dividing the flatten color back out by the coverage was
/// tried first: it multiplies whatever the pass moved at an outline by up to ten, and the partly
/// covered pixels came out 22 levels too light on average.)
void giveRenderAlpha(QImage& picture, const QImage& render, const QImage& flattened) {
    const int width = picture.width();
    const bool haveFlattened = flattened.size() == picture.size();
    const uchar* renderBits = render.constBits();
    const uchar* flattenedBits = haveFlattened ? flattened.constBits() : nullptr;
    uchar* bits = picture.bits();
    const qsizetype renderStride = render.bytesPerLine();
    const qsizetype flattenedStride = haveFlattened ? flattened.bytesPerLine() : 0;
    const qsizetype stride = picture.bytesPerLine();
    parallelFor(picture.height(), [&](int y) {
        const uchar* r = renderBits + y * renderStride;
        const uchar* f = haveFlattened ? flattenedBits + y * flattenedStride : nullptr;
        uchar* p = bits + y * stride;
        for (int x = 0; x < width; ++x, r += 4, p += 4) {
            const int alpha = r[3];
            p[3] = static_cast<uchar>(alpha);
            if (alpha == 255 || alpha == 0 || f == nullptr) {
                continue;
            }
            for (int c = 0; c < 3; ++c) {
                const int v = static_cast<int>(r[c]) + static_cast<int>(p[c]) - static_cast<int>(f[4 * x + c]);
                p[c] = static_cast<uchar>(std::clamp(v, 0, 255));
            }
        }
    });
}

/// POSESTUDIO_ENHANCE_KEEP_TO_RENDER=1 is the keep as it was until 2026-12-13: made at the render's
/// size against the render's OWN colors (black where a transparent render is empty) instead of
/// the flattened picture the pass saw, and the result given the render's alpha with nothing else
/// — the A/B of the dark outline on a transparent render (broughtBack, giveRenderAlpha).
bool keepToRender() {
    static const bool on = qEnvironmentVariableIsSet("POSESTUDIO_ENHANCE_KEEP_TO_RENDER");
    return on;
}

/// POSESTUDIO_ENHANCE_TRACE=1 prints what the application's own share of a pass costs (the
/// render written for the helper, its picture read and brought back, the matte, the mix).
void traceTime(const char* what, const QElapsedTimer& timer, const QSize& size = QSize()) {
    static const bool on = qEnvironmentVariableIsSet("POSESTUDIO_ENHANCE_TRACE");
    if (on) {
        qInfo().noquote() << QStringLiteral("[enhance-time] %1: %2 ms%3")
                                 .arg(QLatin1String(what))
                                 .arg(timer.nsecsElapsed() / 1.0e6, 0, 'f', 1)
                                 .arg(size.isValid() ? QStringLiteral(" (%1 x %2)").arg(size.width()).arg(size.height()) : QString());
    }
}

} // namespace

EnhanceStage::EnhanceStage(QObject* parent) : QObject(parent) {}

EnhanceStage::~EnhanceStage() {
    if (EnhanceService* service = EnhanceService::existing()) {
        service->cancel(this);
    }
}

void EnhanceStage::connectService() {
    if (m_connected) {
        return;
    }
    EnhanceService* service = EnhanceService::instance();
    if (service == nullptr) {
        return;
    }
    m_connected = true;
    connect(service, &EnhanceService::progress, this, [this](QObject* owner, const QString& stage, int step, int steps) {
        if (owner != this || m_state != State::Running) {
            return;
        }
        m_stage = stage;
        m_step = step;
        m_steps = steps;
        emit stateChanged();
    });
    connect(service, &EnhanceService::finished, this,
            [this](QObject* owner, const QString& output, int, int, double seconds) {
                if (owner == this && m_state == State::Running) {
                    jobFinished(output, seconds);
                }
            });
    connect(service, &EnhanceService::failed, this, [this](QObject* owner, const QString& message) {
        if (owner == this && m_state == State::Running) {
            jobEnded(message);
        }
    });
    connect(service, &EnhanceService::interrupted, this, [this](QObject* owner, const QString& why) {
        if (owner == this && m_state == State::Running) {
            jobEnded(why, State::Interrupted); // (nothing failed: the card was needed elsewhere)
        }
    });
}

void EnhanceStage::setState(State state, const QString& message) {
    const bool wasRunning = m_state == State::Running;
    m_state = state;
    m_message = message;
    if (state != State::Unavailable) {
        m_wantsDownload.clear();
    }
    if (state != State::Running) {
        m_stage.clear();
        m_step = 0;
        m_steps = 0;
    }
    emit stateChanged();
    if (wasRunning != (state == State::Running)) {
        emit runningChanged(state == State::Running);
    }
}

QString EnhanceStage::effectivePrompt(const EnhanceSettings& settings, const EnhanceRecipe& recipe) {
    const QString own = settings.prompt.trimmed();
    return own.isEmpty() ? recipe.prompt : own;
}

QString EnhanceStage::effectiveNegative(const EnhanceSettings& settings, const EnhanceRecipe& recipe) {
    return settings.negativeIsOwn ? recipe.negative.trimmed() : settings.negative.trimmed();
}

QString EnhanceStage::recipeMark(const EnhanceModelChoice& choice) {
    const EnhanceRecipe& r = choice.recipe;
    return QStringList{r.recipe,
                       QString::number(r.steps),
                       QString::number(r.cfg),
                       r.sampler,
                       QString::number(r.denoiseLow),
                       QString::number(r.denoiseHigh),
                       QString::number(r.maxPixels),
                       QString::number(r.flashAttention ? 1 : 0),
                       QString::number(r.negativeCfg),
                       r.closeupHand,
                       r.closeupFoot,
                       QString::number(r.closeupDenoiseLow),
                       QString::number(r.closeupDenoiseHigh),
                       QString::number(r.closeupSize),
                       choice.model.diffusion,
                       choice.model.textEncoder,
                       choice.model.vae}
        .join(QChar(0x1f));
}

QString EnhanceStage::recipeMarkFor(const QString& modelKey) {
    EnhanceService* service = EnhanceService::helperPresent() ? EnhanceService::instance() : nullptr;
    const EnhanceModelChoice* choice = service != nullptr ? service->choice(service->pickChoice(modelKey)) : nullptr;
    return choice != nullptr ? recipeMark(*choice) : QString();
}

void EnhanceStage::setSettings(const EnhanceSettings& settings) {
    const bool backdropChanged = settings.keepBackdrop != m_settings.keepBackdrop;
    m_settings = settings;
    m_settings.strength = std::clamp(settings.strength, 0, 100);
    m_settings.seed = std::clamp(settings.seed, qint64(0), kMostEnhanceSeed);
    if (backdropChanged) {
        rebuildShown(); // (the result shown with the backdrop kept, or not: no run)
    }
}

bool EnhanceStage::run() {
    if (m_plain.isNull()) {
        return false;
    }
    // A run at these settings in flight, or a result of them kept: nothing to run.
    EnhanceService* service = EnhanceService::helperPresent() ? EnhanceService::instance() : nullptr;
    const QString key = service != nullptr ? service->pickChoice(m_settings.modelKey) : QString();
    const EnhanceModelChoice* choice = service != nullptr ? service->choice(key) : nullptr;
    const QString prompt = choice != nullptr ? effectivePrompt(m_settings, choice->recipe) : m_settings.prompt.trimmed();
    const QString negative = choice != nullptr ? effectiveNegative(m_settings, choice->recipe) : m_settings.negative.trimmed();
    const bool closeups = choice != nullptr && m_settings.closeups && choice->recipe.hasCloseups();
    // (… and the model's own settings, which the user may have edited in the file beside it since
    // the result kept was made: another recipe is another result.)
    const QString recipe = choice != nullptr ? recipeMark(*choice) : QString();
    QStringList leftOut;
    const QVector<EnhanceJobLora> loras =
        service != nullptr ? service->lorasFor(key, m_settings.loras, &leftOut) : QVector<EnhanceJobLora>();
    // (Said whether or not a run starts: a LoRA chosen for another model, beside a result kept that
    // was made without it, is left out of what is shown as much as of a new run.)
    m_leftOutLoras = leftOut;
    if (m_state == State::Running && m_runStrength == m_settings.strength && m_runSeed == m_settings.seed
        && m_runModel == key && m_runPrompt == prompt && m_runNegative == negative && m_runCloseups == closeups
        && m_runLoras == loras && m_runRecipe == recipe) {
        return true;
    }
    if (m_state == State::Running) {
        if (EnhanceService* running = EnhanceService::existing()) {
            running->cancel(this); // (a run at other settings: this one replaces it)
        }
        m_phase = Phase::Whole;
    }
    // (A result kept from a run that was stopped or failed AMONG its close-ups has some of them laid
    // in: it is the result of neither setting, and either runs again.)
    const bool partial = !m_enhancedCloseups && m_enhancedCloseupCount > 0;
    if (!m_enhanced.isNull() && m_enhancedStrength == m_settings.strength && m_enhancedSeed == m_settings.seed
        && m_enhancedModel == key && !key.isEmpty() && m_enhancedPrompt == prompt && m_enhancedNegative == negative && m_enhancedCloseups == closeups
        && m_enhancedLoras == loras && m_enhancedRecipe == recipe && !partial) {
        setState(State::Done);
        rebuildShown();
        return true;
    }
    start();
    return true;
}

namespace {

/// A FEATHER: @p plane (w x h values of 0..255) blurred in place by two box blurs a way — near a
/// Gaussian — of @p radius pixels, the picture's edge repeated beyond it. Each box is a RUNNING
/// SUM (one value in and one out a pixel, whatever the radius; in double, so a row of thousands
/// drifts by nothing): summed afresh at every pixel, as it was, a 4K matte cost 17 readings a
/// pixel a pass and a close-up's mask grew with the cube of its side.
void featherPlane(std::vector<float>& plane, int w, int h, int radius) {
    if (radius <= 0 || w < 1 || h < 1 || plane.size() != static_cast<std::size_t>(w) * h) {
        return;
    }
    const double       share = 1.0 / static_cast<double>(2 * radius + 1);
    std::vector<float> other(plane.size());
    const auto boxRows = [&](const std::vector<float>& in, std::vector<float>& out) {
        parallelFor(h, [&](int y) {
            const float* src = &in[static_cast<std::size_t>(y) * w];
            float*       dst = &out[static_cast<std::size_t>(y) * w];
            double       sum = 0.0;
            for (int k = -radius; k <= radius; ++k) {
                sum += src[std::clamp(k, 0, w - 1)];
            }
            for (int x = 0; x < w; ++x) {
                dst[x] = static_cast<float>(sum * share);
                sum += static_cast<double>(src[std::min(x + radius + 1, w - 1)]) - static_cast<double>(src[std::max(x - radius, 0)]);
            }
        });
    };
    const auto boxColumns = [&](const std::vector<float>& in, std::vector<float>& out) {
        // (A row of sums, a row taken in and a row let go a step: rows are read along, never down.)
        std::vector<double> sums(static_cast<std::size_t>(w), 0.0);
        for (int k = -radius; k <= radius; ++k) {
            const float* row = &in[static_cast<std::size_t>(std::clamp(k, 0, h - 1)) * w];
            for (int x = 0; x < w; ++x) {
                sums[static_cast<std::size_t>(x)] += row[x];
            }
        }
        for (int y = 0; y < h; ++y) {
            float*       dst = &out[static_cast<std::size_t>(y) * w];
            const float* comes = &in[static_cast<std::size_t>(std::min(y + radius + 1, h - 1)) * w];
            const float* goes = &in[static_cast<std::size_t>(std::max(y - radius, 0)) * w];
            for (int x = 0; x < w; ++x) {
                dst[x] = static_cast<float>(sums[static_cast<std::size_t>(x)] * share);
                sums[static_cast<std::size_t>(x)] += static_cast<double>(comes[x]) - static_cast<double>(goes[x]);
            }
        }
    };
    for (int pass = 0; pass < 2; ++pass) {
        boxRows(plane, other);
        boxColumns(other, plane);
    }
}

/// @p plane as a Grayscale8 picture.
QImage planeAsGrey(const std::vector<float>& plane, int w, int h) {
    QImage grey(w, h, QImage::Format_Grayscale8);
    for (int y = 0; y < h; ++y) {
        uchar* row = grey.scanLine(y);
        for (int x = 0; x < w; ++x) {
            row[x] = static_cast<uchar>(std::lround(std::clamp(plane[static_cast<std::size_t>(y) * w + x], 0.0f, 255.0f)));
        }
    }
    return grey;
}

/// THE MATTE the backdrop is kept by: the render's coverage, lightly feathered — by a radius a
/// 500th of the picture's longer side, at least two pixels — so the seam between the pass's figure
/// and the render's backdrop is no cut line.
QImage featheredMatte(const QImage& coverage) {
    const QImage grey = coverage.convertToFormat(QImage::Format_Grayscale8);
    const int w = grey.width();
    const int h = grey.height();
    if (w < 2 || h < 2) {
        return grey;
    }
    std::vector<float> plane(static_cast<std::size_t>(w) * h);
    for (int y = 0; y < h; ++y) {
        const uchar* row = grey.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            plane[static_cast<std::size_t>(y) * w + x] = row[x];
        }
    }
    featherPlane(plane, w, h, std::max(2, static_cast<int>(std::lround(std::max(w, h) / 500.0))));
    return planeAsGrey(plane, w, h);
}

} // namespace

void EnhanceStage::setPicture(const QImage& plain, const QImage& coverage, const std::vector<RenderPart>& parts) {
    if (m_state == State::Running) {
        if (EnhanceService* service = EnhanceService::existing()) {
            service->cancel(this);
        }
    }
    QElapsedTimer timer;
    timer.start();
    m_plain = plain.convertToFormat(QImage::Format_RGBA8888);
    // (The coverage alone is taken: its feathered matte is made when a result is first shown with
    // the backdrop kept — rebuildShown — and never for a render no pass is run on.)
    m_coverage = (!coverage.isNull() && coverage.size() == m_plain.size()) ? coverage : QImage();
    m_matte = QImage();
    traceTime("the picture taken", timer, m_plain.size());
    m_parts.clear();
    for (const RenderPart& part : parts) {
        // (Masks of a picture of another size would be laid in at the wrong place: none.)
        if (part.width > 0 && part.height > 0 && part.x >= 0 && part.y >= 0 && part.x + part.width <= m_plain.width()
            && part.y + part.height <= m_plain.height()
            && part.mask.size() == static_cast<std::size_t>(part.width) * part.height) {
            m_parts.push_back(part);
        }
    }
    forgetResult();
    setState(State::Idle);
    rebuildShown();
}

// The result kept, the run's picture so far and the picture the pass was handed are let go: they
// were of the render that has just been replaced, or cleared.
void EnhanceStage::forgetResult() {
    m_enhanced = QImage();
    m_working = QImage();
    m_input = QImage();
    m_phase = Phase::Whole;
    m_enhancedStrength = -1;
    m_enhancedSeed = -1;
    m_enhancedModel.clear();
    m_enhancedPrompt.clear();
    m_enhancedNegative.clear();
    m_enhancedLoras.clear();
    m_enhancedCloseups = false;
    m_enhancedCloseupCount = 0;
    m_enhancedRecipe.clear();
    m_mixed = QImage();
    m_mixedOf = 0;
    // (The file the pass was handed goes with the picture: an uncompressed PNG of the render's
    // size, which a run that ends without the stage's destructor — a scripted one — left in the
    // temporary folder for good.)
    if (m_temp && m_temp->isValid()) {
        QFile::remove(m_temp->filePath(QStringLiteral("render.png")));
    }
}

void EnhanceStage::clear() {
    if (m_state == State::Running) {
        if (EnhanceService* service = EnhanceService::existing()) {
            service->cancel(this);
        }
    }
    m_plain = QImage();
    m_coverage = QImage();
    m_matte = QImage();
    m_parts.clear();
    forgetResult();
    m_comparing = false;
    setState(State::Idle);
    rebuildShown();
}

void EnhanceStage::stop() {
    if (m_state != State::Running) {
        return;
    }
    if (EnhanceService* service = EnhanceService::existing()) {
        service->cancel(this); // (ends the helper's job; the owner is not told: this is the owner)
    }
    if (m_phase == Phase::Closeup && !m_working.isNull()) {
        // (Stopped among the close-ups: the whole pass's picture is a result — without all of them.)
        finishRun(std::move(m_working), false, m_closeupIndex, State::Stopped);
        return;
    }
    m_phase = Phase::Whole;
    setState(State::Stopped);
    rebuildShown();
}

void EnhanceStage::start() {
    m_wantsDownload.clear();
    if (!EnhanceService::helperPresent()) {
        setState(State::Unavailable, tr("This copy of PoseStudio has no AI Enhance engine."));
        rebuildShown();
        return;
    }
    connectService();
    EnhanceService* service = EnhanceService::instance();
    if (service == nullptr) {
        return; // (the application is quitting)
    }
    const QString key = service->pickChoice(m_settings.modelKey);
    const EnhanceModelChoice* choice = service->choice(key);
    if (choice == nullptr) {
        setState(State::Unavailable, tr("No AI Enhance model is installed."));
        rebuildShown();
        return;
    }
    if (!choice->ready) {
        const QString wants = choice->standard ? choice->manifestId : QString();
        setState(State::Unavailable, choice->note.isEmpty() ? tr("%1 cannot run.").arg(choice->name)
                                                            : tr("%1: %2").arg(choice->name, choice->note));
        m_wantsDownload = wants;
        emit stateChanged();
        rebuildShown();
        return;
    }
    if (!m_temp) {
        m_temp = std::make_unique<QTemporaryDir>();
    }
    if (!m_temp->isValid()) {
        setState(State::Failed, tr("No temporary folder could be made for the AI Enhance pass."));
        rebuildShown();
        return;
    }
    // The render as the pass sees it: flattened onto the viewport's grey — made and written ONCE A
    // PICTURE (m_input is let go with the picture): a run at another Strength, prompt or model is
    // given the file the first run was.
    const QString inputPath = m_temp->filePath(QStringLiteral("render.png"));
    if (m_input.size() != m_plain.size() || !QFileInfo::exists(inputPath)) {
        QElapsedTimer timer;
        timer.start();
        // (Four bytes a pixel, the fourth unused: the exposure keep reads it as it reads the render.)
        QImage input(m_plain.size(), QImage::Format_RGBX8888);
        input.fill(kFlattenColor);
        {
            QPainter painter(&input);
            painter.drawImage(0, 0, m_plain);
        }
        traceTime("the render flattened", timer, input.size());
        timer.restart();
        m_input = QImage();
        if (!input.save(inputPath, "PNG", kHandoffPngQuality)) {
            setState(State::Failed, tr("The render could not be written for the AI Enhance pass."));
            rebuildShown();
            return;
        }
        m_input = input;
        traceTime("the render written", timer, input.size());
    }

    const EnhanceRecipe& recipe = choice->recipe;
    EnhanceJob job;
    job.model = choice->model;
    job.model.flashAttention = recipe.flashAttention;
    job.input = inputPath;
    job.output = m_temp->filePath(QStringLiteral("enhanced-%1.png").arg(++m_jobNumber));
    job.recipe = recipe.recipe;
    job.prompt = effectivePrompt(m_settings, recipe);
    job.negative = effectiveNegative(m_settings, recipe);
    job.denoise = recipe.denoiseFor(m_settings.strength);
    job.steps = recipe.steps;
    job.cfg = recipe.cfgFor(job.negative);
    job.sampler = recipe.sampler;
    job.seed = m_settings.seed; // (the close-ups too: m_closeupBase is this job)
    job.maxPixels = recipe.maxPixels;
    m_leftOutLoras.clear();
    job.loras = service->lorasFor(key, m_settings.loras, &m_leftOutLoras);
    for (const QString& gone : std::as_const(m_leftOutLoras)) {
        qInfo().noquote() << "[enhance] a LoRA left out of the pass:" << gone;
    }

    m_runStrength = m_settings.strength;
    m_runSeed = m_settings.seed;
    m_runModel = key;
    m_runPrompt = job.prompt;
    m_runNegative = job.negative;
    m_runLoras = job.loras;
    m_runRecipe = recipeMark(*choice);
    m_runCloseups = m_settings.closeups && recipe.hasCloseups();
    m_closeupQueue = m_runCloseups ? planCloseups(recipe) : std::vector<Closeup>();
    m_closeupIndex = 0;
    m_closeupBase = job;
    m_closeupBase.prompt.clear();
    m_working = QImage();
    m_phase = Phase::Whole;
    // (The close-ups' prompts and size, from the recipe; the base's denoise is theirs.)
    m_closeupBase.denoise = recipe.closeupDenoiseFor(m_settings.strength);
    m_closeupBase.maxPixels = static_cast<qint64>(recipe.closeupSize) * recipe.closeupSize;
    m_closeupHand = recipe.closeupHand;
    m_closeupFoot = recipe.closeupFoot;
    m_closeupSize = recipe.closeupSize;
    setState(State::Running);
    service->run(this, job);
    rebuildShown();
}

QImage EnhanceStage::broughtBack(const QString& output) const {
    QElapsedTimer timer;
    timer.start();
    QImage result(output);
    if (result.isNull() || m_input.size() != m_plain.size()) {
        return QImage();
    }
    result = result.convertToFormat(QImage::Format_RGBA8888);
    traceTime("the pass's picture read", timer, result.size());
    timer.restart();
    // THE KEEP IS MADE AT THE PASS'S SIZE, against what the pass SAW. The pass runs at about a
    // megapixel (the recipe's maxPixels) and its picture is then enlarged to the render's size: an
    // enlarged picture has no more in it than the small one, so the keep of the small one, enlarged,
    // is the keep of the large one (on a 4K render the two differ by two levels at most and by 0.04
    // on average: measured) at an eighth of the work — 0.6 s of the GUI thread at 4K. And the
    // render it is kept to is the FLATTENED one (m_input), the picture the pass was given: kept to
    // the render's own colors, a transparent render — black where it is empty, where the pass saw
    // the flatten grey — had the figure darkened all along its outline (14 levels in a band of a
    // dozen pixels, the whole of a thin arm).
    const bool keep = !qEnvironmentVariableIsSet("POSESTUDIO_ENHANCE_NO_KEEP");
    if (keep) {
        const bool atPassSize = result.size() != m_plain.size() && !keepToRender()
                                && !qEnvironmentVariableIsSet("POSESTUDIO_ENHANCE_KEEP_AT_RENDER_SIZE");
        QImage seen = keepToRender() ? m_plain : m_input;
        if (atPassSize) {
            seen = m_input.scaled(result.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGBX8888);
        } else if (result.size() != m_plain.size()) {
            result = result.scaled(m_plain.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                         .convertToFormat(QImage::Format_RGBA8888);
        }
        enhance::ExposureKeepSettings settings;
        if (qEnvironmentVariableIsSet("POSESTUDIO_ENHANCE_KEEP_AS_FIRST")) {
            // (The keep as first built: guided by the render, every pixel weighing the same. It
            // paints the render's silhouette back where the pass moved one: exposurekeep.h.)
            settings.moveTolerance = 0.0;
            settings.guideByRender = true;
        }
        enhance::keepExposure(seen.constBits(), static_cast<std::size_t>(seen.bytesPerLine()), result.constBits(),
                              static_cast<std::size_t>(result.bytesPerLine()), result.bits(),
                              static_cast<std::size_t>(result.bytesPerLine()), result.width(), result.height(), settings);
        traceTime("the exposure keep", timer, result.size());
        timer.restart();
    }
    if (result.size() != m_plain.size()) {
        result = result.scaled(m_plain.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                     .convertToFormat(QImage::Format_RGBA8888);
    }
    // (Still the picture of the FLATTENED render, opaque: the render's alpha is given at the run's
    // end — finishRun — once the close-ups, pictures of the flattened render too, are laid in.)
    traceTime("brought to the render's size", timer, result.size());
    return result;
}

void EnhanceStage::jobFinished(const QString& output, double seconds) {
    if (m_phase == Phase::Closeup) {
        if (!layCloseup(output)) {
            jobEnded(tr("A close-up's picture could not be read."));
            return;
        }
        QFile::remove(output);
        m_seconds += seconds;
        ++m_closeupIndex;
        startNextCloseup();
        return;
    }
    QImage result = broughtBack(output);
    if (result.isNull()) {
        jobEnded(tr("The AI Enhance pass's picture could not be read."));
        return;
    }
    QFile::remove(output);
    m_seconds = seconds;
    if (!m_closeupQueue.empty()) {
        m_working = std::move(result);
        m_phase = Phase::Closeup;
        m_closeupIndex = 0;
        startNextCloseup();
        return;
    }
    finishRun(std::move(result), m_runCloseups, 0, State::Done);
}

void EnhanceStage::finishRun(QImage result, bool withCloseups, int closeupsMade, State end, const QString& message) {
    if (!result.isNull() && result.size() == m_plain.size()) {
        QElapsedTimer timer;
        timer.start();
        giveRenderAlpha(result, m_plain, keepToRender() ? QImage() : m_input);
        traceTime("the render's alpha given", timer, result.size());
    }
    m_enhanced = std::move(result);
    m_working = QImage();
    m_phase = Phase::Whole;
    m_enhancedStrength = m_runStrength;
    m_enhancedSeed = m_runSeed;
    m_enhancedModel = m_runModel;
    m_enhancedPrompt = m_runPrompt;
    m_enhancedNegative = m_runNegative;
    m_enhancedLoras = m_runLoras;
    m_enhancedRecipe = m_runRecipe;
    m_enhancedCloseups = withCloseups;
    m_enhancedCloseupCount = closeupsMade;
    if (m_state == State::Running) {
        setState(end, message); // (said once: the run's own end, not a Done on the way to it)
    }
    rebuildShown();
}

namespace {

/// What a part's box covers of its square (the close-up's crop), as a Grayscale8 picture of the
/// square's size, feathered by @p radius pixels (featherPlane).
QImage closeupMask(const RenderPart& part, const QRect& crop, int radius) {
    const int w = crop.width();
    const int h = crop.height();
    std::vector<float> a(static_cast<std::size_t>(w) * h, 0.0f);
    for (int y = 0; y < part.height; ++y) {
        const int cy = part.y + y - crop.y();
        if (cy < 0 || cy >= h) {
            continue;
        }
        for (int x = 0; x < part.width; ++x) {
            const int cx = part.x + x - crop.x();
            if (cx >= 0 && cx < w) {
                a[static_cast<std::size_t>(cy) * w + cx] = part.mask[static_cast<std::size_t>(y) * part.width + x];
            }
        }
    }
    featherPlane(a, w, h, radius);
    return planeAsGrey(a, w, h);
}

/// A close-up's square is 2.2 times its part's extent (at least kLeastCloseupSide pixels).
constexpr double kCloseupReach = 2.2;
constexpr int kLeastCloseupSide = 160;
/// A part the whole pass already saw at this share of a close-up's size or more gets none: the
/// close-up would add little (the whole pass runs at about a megapixel).
constexpr double kCloseupLeastGain = 1.5;

} // namespace

std::vector<EnhanceStage::Closeup> EnhanceStage::planCloseups(const EnhanceRecipe& recipe) const {
    std::vector<Closeup> plan;
    if (m_plain.isNull() || !recipe.hasCloseups()) {
        return plan;
    }
    const int width = m_plain.width();
    const int height = m_plain.height();
    const double pixels = static_cast<double>(width) * height;
    const double wholeScale = std::min(1.0, std::sqrt(static_cast<double>(recipe.maxPixels) / std::max(1.0, pixels)));
    for (std::size_t i = 0; i < m_parts.size(); ++i) {
        const RenderPart& part = m_parts[i];
        const QString& prompt = renderPartIsHand(part.label) ? recipe.closeupHand : recipe.closeupFoot;
        if (prompt.trimmed().isEmpty()) {
            continue;
        }
        // The flesh's own extent within the part's box.
        int x0 = part.width, y0 = part.height, x1 = -1, y1 = -1;
        for (int y = 0; y < part.height; ++y) {
            for (int x = 0; x < part.width; ++x) {
                if (part.mask[static_cast<std::size_t>(y) * part.width + x] > 32) {
                    x0 = std::min(x0, x);
                    y0 = std::min(y0, y);
                    x1 = std::max(x1, x);
                    y1 = std::max(y1, y);
                }
            }
        }
        if (x1 < x0 || y1 < y0) {
            continue;
        }
        const int extent = std::max(x1 - x0 + 1, y1 - y0 + 1);
        int side = std::max(kLeastCloseupSide, static_cast<int>(std::lround(kCloseupReach * extent)));
        side = std::min(side, std::min(width, height));
        if (static_cast<double>(recipe.closeupSize) / side < kCloseupLeastGain * wholeScale) {
            continue;
        }
        const int cx = part.x + (x0 + x1 + 1) / 2;
        const int cy = part.y + (y0 + y1 + 1) / 2;
        const int left = std::clamp(cx - side / 2, 0, width - side);
        const int top = std::clamp(cy - side / 2, 0, height - side);
        plan.push_back({static_cast<int>(i), QRect(left, top, side, side)});
    }
    return plan;
}

void EnhanceStage::startNextCloseup() {
    if (m_closeupIndex >= static_cast<int>(m_closeupQueue.size())) {
        finishRun(std::move(m_working), true, static_cast<int>(m_closeupQueue.size()), State::Done);
        return;
    }
    // (A close-up that cannot be started ends the run as one that failed does: the whole pass's
    // picture is the result, marked as lacking close-ups — so that it is not taken for the
    // result of a run without them.)
    const auto endWithout = [this] {
        finishRun(std::move(m_working), false, m_closeupIndex, State::Failed,
                  tr("A close-up could not be started. The whole picture's pass is shown, without all of its close-ups."));
    };
    EnhanceService* service = EnhanceService::existing();
    if (service == nullptr || !m_temp || m_input.isNull()) {
        endWithout();
        return;
    }
    const Closeup& closeup = m_closeupQueue[static_cast<std::size_t>(m_closeupIndex)];
    const RenderPart& part = m_parts[static_cast<std::size_t>(closeup.part)];
    // The part's square cropped from the RENDER and enlarged to the close-up's size (the helper
    // only ever scales down).
    const QImage crop = m_input.copy(closeup.crop).scaled(m_closeupSize, m_closeupSize, Qt::IgnoreAspectRatio,
                                                          Qt::SmoothTransformation);
    const QString inputPath = m_temp->filePath(QStringLiteral("closeup.png"));
    if (!crop.save(inputPath, "PNG", kHandoffPngQuality)) {
        endWithout();
        return;
    }
    EnhanceJob job = m_closeupBase;
    job.input = inputPath;
    job.output = m_temp->filePath(QStringLiteral("closeup-%1.png").arg(++m_jobNumber));
    job.prompt = renderPartIsHand(part.label) ? m_closeupHand : m_closeupFoot;
    m_stage.clear();
    m_step = 0;
    m_steps = 0;
    emit stateChanged();
    service->run(this, job);
}

bool EnhanceStage::layCloseup(const QString& output) {
    const Closeup& closeup = m_closeupQueue[static_cast<std::size_t>(m_closeupIndex)];
    const RenderPart& part = m_parts[static_cast<std::size_t>(closeup.part)];
    const QRect& r = closeup.crop;
    QElapsedTimer timer;
    timer.start();
    QImage result(output);
    if (result.isNull() || m_working.isNull()) {
        return false;
    }
    result = result.convertToFormat(QImage::Format_RGBA8888)
                 .scaled(r.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                 .convertToFormat(QImage::Format_RGBA8888);
    // (Kept to what the close-up's pass SAW: the flattened render's square, as the whole pass is.)
    const QImage renderCrop = (keepToRender() ? m_plain : m_input).copy(r);
    if (!qEnvironmentVariableIsSet("POSESTUDIO_ENHANCE_NO_KEEP")) {
        enhance::keepExposure(renderCrop.constBits(), static_cast<std::size_t>(renderCrop.bytesPerLine()),
                              result.constBits(), static_cast<std::size_t>(result.bytesPerLine()), result.bits(),
                              static_cast<std::size_t>(result.bytesPerLine()), result.width(), result.height(), {});
    }
    const int radius = std::max(2, static_cast<int>(std::lround(r.width() / 120.0)));
    const QImage mask = closeupMask(part, r, radius);
    for (int y = 0; y < r.height(); ++y) {
        const uchar* m = mask.constScanLine(y);
        const uchar* c = result.constScanLine(y);
        uchar* w = m_working.scanLine(r.y() + y) + 4 * r.x();
        for (int x = 0; x < r.width(); ++x) {
            const float k = static_cast<float>(m[x]) / 255.0f;
            if (k <= 0.0f) {
                continue;
            }
            for (int ch = 0; ch < 3; ++ch) { // (the alpha stays the render's)
                const float v = static_cast<float>(w[4 * x + ch]) + k * (static_cast<float>(c[4 * x + ch]) - static_cast<float>(w[4 * x + ch]));
                w[4 * x + ch] = static_cast<uchar>(std::lround(std::clamp(v, 0.0f, 255.0f)));
            }
        }
    }
    traceTime("a close-up laid in", timer, r.size());
    return true;
}

void EnhanceStage::jobEnded(const QString& message, State end) {
    if (m_phase == Phase::Closeup && !m_working.isNull()) {
        // (A close-up failed or was ended: the whole pass's picture is a result — without them.
        // The note after the message's own first line: what follows that may be the helper's last
        // log lines, which the window shows apart.)
        const qsizetype lineEnd = message.indexOf(QLatin1Char('\n'));
        const QString   note = tr("%1 The whole picture's pass is shown, without all of its close-ups.")
                                   .arg(lineEnd < 0 ? message : message.left(lineEnd));
        finishRun(std::move(m_working), false, m_closeupIndex, end, lineEnd < 0 ? note : note + message.mid(lineEnd));
        return;
    }
    m_phase = Phase::Whole;
    setState(end, message);
    rebuildShown();
}

void EnhanceStage::setComparing(bool comparing) {
    if (m_comparing == comparing) {
        return;
    }
    m_comparing = comparing;
    rebuildShown();
}

void EnhanceStage::rebuildShown() {
    // (A result kept is of THIS picture — a new one lets it go — and stays shown through a run
    // under way, failed or stopped: a run changes what is shown only when it has made a picture.)
    // SAID ONLY WHEN WHAT IS SHOWN IS ANOTHER PICTURE: this is reached from every end of a run and
    // every setting that might change the picture, and a listener takes the picture afresh at each
    // word (the Render window re-fits and redraws it: megabytes at 4K).
    const qint64 shownBefore = m_shown.cacheKey();
    const bool   enhancedBefore = m_showsEnhanced;
    const auto   say = [&] {
        if (m_shown.cacheKey() != shownBefore || m_showsEnhanced != enhancedBefore) {
            emit shownChanged();
        }
    };
    const bool showResult = !m_comparing && !m_enhanced.isNull() && m_enhanced.size() == m_plain.size();
    if (!showResult) {
        m_shown = m_plain;
        m_showsEnhanced = false;
        say();
        return;
    }
    // (The backdrop kept: the pass's picture by the render's coverage, the render's own beside it.)
    const bool keep = m_settings.keepBackdrop && !m_coverage.isNull() && m_coverage.size() == m_plain.size();
    if (keep && m_matte.size() != m_plain.size()) {
        QElapsedTimer timer;
        timer.start();
        m_matte = featheredMatte(m_coverage);
        traceTime("the backdrop's matte", timer, m_matte.size());
    }
    if (!keep) {
        m_shown = m_enhanced;
    } else if (!m_mixed.isNull() && m_mixedOf == m_enhanced.cacheKey()) {
        m_shown = m_mixed; // (the mix of this result, made before: Compare let go, a run that kept it)
    } else {
        QElapsedTimer timer;
        timer.start();
        QImage mixed(m_plain.size(), QImage::Format_RGBA8888);
        const int width = m_plain.width();
        // (Raw rows taken here: scanLine() on a QImage from the workers would each ask it to detach.)
        const uchar* plainBits = m_plain.constBits();
        const uchar* enhancedBits = m_enhanced.constBits();
        const uchar* matteBits = m_matte.constBits();
        uchar* mixedBits = mixed.bits();
        const qsizetype plainStride = m_plain.bytesPerLine();
        const qsizetype enhancedStride = m_enhanced.bytesPerLine();
        const qsizetype matteStride = m_matte.bytesPerLine();
        const qsizetype mixedStride = mixed.bytesPerLine();
        parallelFor(m_plain.height(), [&](int y) {
            const uchar* p = plainBits + y * plainStride;
            const uchar* e = enhancedBits + y * enhancedStride;
            const uchar* m = matteBits + y * matteStride;
            uchar* out = mixedBits + y * mixedStride;
            for (int x = 0; x < width * 4; ++x) {
                const float k = static_cast<float>(m[x / 4]) / 255.0f;
                const float v = static_cast<float>(p[x]) + k * (static_cast<float>(e[x]) - static_cast<float>(p[x]));
                out[x] = static_cast<uchar>(std::lround(std::clamp(v, 0.0f, 255.0f)));
            }
        });
        m_mixed = std::move(mixed);
        m_mixedOf = m_enhanced.cacheKey();
        m_shown = m_mixed;
        traceTime("the backdrop kept (the mix)", timer, m_shown.size());
    }
    m_showsEnhanced = true;
    say();
}

} // namespace pose
