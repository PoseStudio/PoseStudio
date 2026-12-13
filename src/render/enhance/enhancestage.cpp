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
#include <QFile>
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

/// The seed of every run: the same render at the same settings gives the same picture
/// (POSESTUDIO_ENHANCE_SEED names another).
qint64 runSeed() {
    bool ok = false;
    const qint64 lever = qEnvironmentVariable("POSESTUDIO_ENHANCE_SEED").toLongLong(&ok);
    return ok ? lever : 42;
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
            jobEnded(why);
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

void EnhanceStage::setSettings(const EnhanceSettings& settings) {
    const bool backdropChanged = settings.keepBackdrop != m_settings.keepBackdrop;
    m_settings = settings;
    m_settings.strength = std::clamp(settings.strength, 0, 100);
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
    if (m_state == State::Running && m_runStrength == m_settings.strength && m_runModel == key && m_runPrompt == prompt
        && m_runNegative == negative && m_runCloseups == closeups) {
        return true;
    }
    if (m_state == State::Running) {
        if (EnhanceService* running = EnhanceService::existing()) {
            running->cancel(this); // (a run at other settings: this one replaces it)
        }
        m_phase = Phase::Whole;
    }
    if (!m_enhanced.isNull() && m_enhancedStrength == m_settings.strength && m_enhancedModel == key && !key.isEmpty()
        && m_enhancedPrompt == prompt && m_enhancedNegative == negative && m_enhancedCloseups == closeups) {
        setState(State::Done);
        rebuildShown();
        return true;
    }
    start();
    return true;
}

namespace {

/// THE MATTE the backdrop is kept by: the render's coverage, lightly feathered — two box blurs a
/// way (near a Gaussian) of a radius a 500th of the picture's longer side, at least a pixel and a
/// half — so the seam between the pass's figure and the render's backdrop is no cut line.
QImage featheredMatte(const QImage& coverage) {
    QImage matte = coverage.convertToFormat(QImage::Format_Grayscale8);
    const int w = matte.width();
    const int h = matte.height();
    if (w < 2 || h < 2) {
        return matte;
    }
    const int radius = std::max(2, static_cast<int>(std::lround(std::max(w, h) / 500.0)));
    std::vector<float> a(static_cast<std::size_t>(w) * h);
    std::vector<float> b(a.size());
    for (int y = 0; y < h; ++y) {
        const uchar* row = matte.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            a[static_cast<std::size_t>(y) * w + x] = row[x];
        }
    }
    const auto boxRows = [&](const std::vector<float>& in, std::vector<float>& out) {
        parallelFor(h, [&](int y) {
            const float* src = &in[static_cast<std::size_t>(y) * w];
            float*       dst = &out[static_cast<std::size_t>(y) * w];
            for (int x = 0; x < w; ++x) {
                float sum = 0.0f;
                for (int k = -radius; k <= radius; ++k) {
                    sum += src[std::clamp(x + k, 0, w - 1)];
                }
                dst[x] = sum / static_cast<float>(2 * radius + 1);
            }
        });
    };
    const auto boxColumns = [&](const std::vector<float>& in, std::vector<float>& out) {
        parallelFor(h, [&](int y) {
            float* dst = &out[static_cast<std::size_t>(y) * w];
            for (int x = 0; x < w; ++x) {
                float sum = 0.0f;
                for (int k = -radius; k <= radius; ++k) {
                    sum += in[static_cast<std::size_t>(std::clamp(y + k, 0, h - 1)) * w + x];
                }
                dst[x] = sum / static_cast<float>(2 * radius + 1);
            }
        });
    };
    for (int pass = 0; pass < 2; ++pass) {
        boxRows(a, b);
        boxColumns(b, a);
    }
    for (int y = 0; y < h; ++y) {
        uchar* row = matte.scanLine(y);
        for (int x = 0; x < w; ++x) {
            row[x] = static_cast<uchar>(std::lround(std::clamp(a[static_cast<std::size_t>(y) * w + x], 0.0f, 255.0f)));
        }
    }
    return matte;
}

} // namespace

void EnhanceStage::setPicture(const QImage& plain, const QImage& coverage, const std::vector<RenderPart>& parts) {
    if (m_state == State::Running) {
        if (EnhanceService* service = EnhanceService::existing()) {
            service->cancel(this);
        }
    }
    m_plain = plain.convertToFormat(QImage::Format_RGBA8888);
    m_matte = (!coverage.isNull() && coverage.size() == m_plain.size()) ? featheredMatte(coverage) : QImage();
    m_parts.clear();
    for (const RenderPart& part : parts) {
        // (Masks of a picture of another size would be laid in at the wrong place: none.)
        if (part.width > 0 && part.height > 0 && part.x >= 0 && part.y >= 0 && part.x + part.width <= m_plain.width()
            && part.y + part.height <= m_plain.height()
            && part.mask.size() == static_cast<std::size_t>(part.width) * part.height) {
            m_parts.push_back(part);
        }
    }
    m_enhanced = QImage();
    m_working = QImage();
    m_input = QImage();
    m_phase = Phase::Whole;
    m_enhancedStrength = -1;
    m_enhancedModel.clear();
    m_enhancedPrompt.clear();
    m_enhancedNegative.clear();
    m_enhancedCloseups = false;
    m_enhancedCloseupCount = 0;
    setState(State::Idle);
    rebuildShown();
}

void EnhanceStage::clear() {
    if (m_state == State::Running) {
        if (EnhanceService* service = EnhanceService::existing()) {
            service->cancel(this);
        }
    }
    m_plain = QImage();
    m_matte = QImage();
    m_parts.clear();
    m_enhanced = QImage();
    m_working = QImage();
    m_input = QImage();
    m_phase = Phase::Whole;
    m_enhancedStrength = -1;
    m_enhancedModel.clear();
    m_enhancedPrompt.clear();
    m_enhancedNegative.clear();
    m_enhancedCloseups = false;
    m_enhancedCloseupCount = 0;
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
        // (Stopped among the close-ups: the whole pass's picture is a result — without them.)
        const int made = m_closeupIndex;
        finishRun(m_working, false);
        m_enhancedCloseupCount = made;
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
    // The render as the pass sees it: flattened onto the viewport's grey.
    QImage input(m_plain.size(), QImage::Format_RGB888);
    input.fill(kFlattenColor);
    {
        QPainter painter(&input);
        painter.drawImage(0, 0, m_plain);
    }
    m_input = input;
    const QString inputPath = m_temp->filePath(QStringLiteral("render.png"));
    if (!input.save(inputPath, "PNG")) {
        setState(State::Failed, tr("The render could not be written for the AI Enhance pass."));
        rebuildShown();
        return;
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
    job.seed = runSeed();
    job.maxPixels = recipe.maxPixels;

    m_runStrength = m_settings.strength;
    m_runModel = key;
    m_runPrompt = job.prompt;
    m_runNegative = job.negative;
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
    QImage result(output);
    if (result.isNull()) {
        return result;
    }
    result = result.convertToFormat(QImage::Format_RGBA8888);
    if (result.size() != m_plain.size()) {
        // (The pass runs at about a megapixel — the recipe's maxPixels — and the picture shown is
        // the render's size.)
        result = result.scaled(m_plain.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                     .convertToFormat(QImage::Format_RGBA8888);
    }
    if (!qEnvironmentVariableIsSet("POSESTUDIO_ENHANCE_NO_KEEP")) {
        enhance::ExposureKeepSettings keep;
        if (qEnvironmentVariableIsSet("POSESTUDIO_ENHANCE_KEEP_AS_FIRST")) {
            // (The keep as first built: guided by the render, every pixel weighing the same. It
            // paints the render's silhouette back where the pass moved one: exposurekeep.h.)
            keep.moveTolerance = 0.0;
            keep.guideByRender = true;
        }
        enhance::keepExposure(m_plain.constBits(), static_cast<std::size_t>(m_plain.bytesPerLine()), result.constBits(),
                              static_cast<std::size_t>(result.bytesPerLine()), result.bits(),
                              static_cast<std::size_t>(result.bytesPerLine()), result.width(), result.height(), keep);
    } else {
        // (The render's alpha all the same: the pass's picture has none.)
        for (int y = 0; y < result.height(); ++y) {
            const uchar* a = m_plain.constScanLine(y);
            uchar* b = result.scanLine(y);
            for (int x = 0; x < result.width(); ++x) {
                b[4 * x + 3] = a[4 * x + 3];
            }
        }
    }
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
    finishRun(std::move(result), m_runCloseups);
}

void EnhanceStage::finishRun(QImage result, bool withCloseups) {
    m_enhanced = std::move(result);
    m_working = QImage();
    m_phase = Phase::Whole;
    m_enhancedStrength = m_runStrength;
    m_enhancedModel = m_runModel;
    m_enhancedPrompt = m_runPrompt;
    m_enhancedNegative = m_runNegative;
    m_enhancedCloseups = withCloseups;
    m_enhancedCloseupCount = withCloseups ? static_cast<int>(m_closeupQueue.size()) : 0;
    if (m_state == State::Running) {
        setState(State::Done);
    }
    rebuildShown();
}

namespace {

/// What a part's box covers of its square (the close-up's crop), as a Grayscale8 picture of the
/// square's size, feathered by two box blurs a way of @p radius pixels.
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
    std::vector<float> b(a.size());
    for (int pass = 0; pass < 2 && radius > 0; ++pass) {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float sum = 0.0f;
                for (int k = -radius; k <= radius; ++k) {
                    sum += a[static_cast<std::size_t>(y) * w + std::clamp(x + k, 0, w - 1)];
                }
                b[static_cast<std::size_t>(y) * w + x] = sum / static_cast<float>(2 * radius + 1);
            }
        }
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float sum = 0.0f;
                for (int k = -radius; k <= radius; ++k) {
                    sum += b[static_cast<std::size_t>(std::clamp(y + k, 0, h - 1)) * w + x];
                }
                a[static_cast<std::size_t>(y) * w + x] = sum / static_cast<float>(2 * radius + 1);
            }
        }
    }
    QImage mask(w, h, QImage::Format_Grayscale8);
    for (int y = 0; y < h; ++y) {
        uchar* row = mask.scanLine(y);
        for (int x = 0; x < w; ++x) {
            row[x] = static_cast<uchar>(std::lround(std::clamp(a[static_cast<std::size_t>(y) * w + x], 0.0f, 255.0f)));
        }
    }
    return mask;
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
        finishRun(m_working, true);
        return;
    }
    EnhanceService* service = EnhanceService::existing();
    if (service == nullptr || !m_temp || m_input.isNull()) {
        finishRun(m_working, false);
        return;
    }
    const Closeup& closeup = m_closeupQueue[static_cast<std::size_t>(m_closeupIndex)];
    const RenderPart& part = m_parts[static_cast<std::size_t>(closeup.part)];
    // The part's square cropped from the RENDER and enlarged to the close-up's size (the helper
    // only ever scales down).
    const QImage crop = m_input.copy(closeup.crop).scaled(m_closeupSize, m_closeupSize, Qt::IgnoreAspectRatio,
                                                          Qt::SmoothTransformation);
    const QString inputPath = m_temp->filePath(QStringLiteral("closeup.png"));
    if (!crop.save(inputPath, "PNG")) {
        finishRun(m_working, false);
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
    QImage result(output);
    if (result.isNull() || m_working.isNull()) {
        return false;
    }
    result = result.convertToFormat(QImage::Format_RGBA8888)
                 .scaled(r.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                 .convertToFormat(QImage::Format_RGBA8888);
    const QImage renderCrop = m_plain.copy(r);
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
    return true;
}

void EnhanceStage::jobEnded(const QString& message) {
    if (m_phase == Phase::Closeup && !m_working.isNull()) {
        // (A close-up failed or was ended: the whole pass's picture is a result — without them.)
        const int made = m_closeupIndex;
        finishRun(m_working, false);
        m_enhancedCloseupCount = made;
        setState(State::Failed, tr("%1 The whole picture's pass is shown, without its close-ups.").arg(message));
        return;
    }
    m_phase = Phase::Whole;
    setState(State::Failed, message);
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
    const bool showResult = !m_comparing && !m_enhanced.isNull() && m_enhanced.size() == m_plain.size();
    if (!showResult) {
        m_shown = m_plain;
        m_showsEnhanced = false;
        emit shownChanged();
        return;
    }
    // (The backdrop kept: the pass's picture by the render's coverage, the render's own beside it.)
    const bool keep = m_settings.keepBackdrop && !m_matte.isNull() && m_matte.size() == m_plain.size();
    if (!keep) {
        m_shown = m_enhanced;
    } else {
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
        m_shown = std::move(mixed);
    }
    m_showsEnhanced = true;
    emit shownChanged();
}

} // namespace pose
