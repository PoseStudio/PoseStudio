// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_backdrop.cpp
 * @brief VulkanWindow's IMAGE BACKDROP (2026-12-11): the picture behind the scene — which file,
 *        its decode and blur off the GUI thread, the undo entry it rides, and the scripted test's
 *        `backdrop` command and `backdrop.*` metrics.
 *
 * WHAT THE WINDOW HOLDS. The picture's PATH is document state (DeferredSceneState::
 * backdropImagePath: File → New forgets it, a project saves it); its DIALS are lighting dials
 * (LightingSettings::backdropMode == kBackdropImage, backdropImage*: the Environment tab's own
 * bracket puts them on the undo stack). A lighting undo entry carries the path beside the dials
 * (registerLightingUndo), so choosing a picture — a path and, from another mode, the mode — is
 * ONE entry, and undo puts both back.
 *
 * THE DECODE (syncBackdropImage). The renderer is given the WORKING image
 * (scene/backdropimage.h: the picture, capped at kMaxSourceSize, blurred where the Blur dial
 * says): decoded on a QtConcurrent worker, the decoded source kept so a Blur scrub only re-blurs.
 * One job at a time — a scrub's steps coalesce into whatever the dials say when the job ends.
 * While the mode is not Image the renderer holds no texture (the source stays cached: switching
 * back is an upload, no decode). A job counts as an environment bake in flight, so a scripted
 * picture waits for it (scriptAwaitEnvironment).
 *
 * A RENDER reads the same working image (backdropWorkingNow: made at once if the worker has not
 * caught up) and lays its path-traced picture over it: captureRenderScene, vulkanwindow_render.cpp.
 */

#include "vulkanwindow.h"

#include "backdropimage.h"
#include "ikscript.h"
#include "librarypaths.h"
#include "scene.h"
#include "vulkanrenderer.h"
#include "vulkanwindow_script_detail.h" // say: a line of the run's log

#include <QDebug>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImage>
#include <QImageReader>
#include <QtConcurrent>

#include <algorithm>
#include <cstring>
#include <memory>
#include <utility>

namespace pose {

namespace {

/// A picture file decoded as the backdrop's source: RGBA8, its EXIF orientation applied, its
/// longer side at most backdrop::kMaxSourceSize (reduced in the decode: a JPEG's DCT scaling
/// does most of it). Null with @p why set when the file cannot be read.
DecodedImagePtr decodeBackdropFile(const QString& path, QString& why) {
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (size.isValid()) {
        const int longer = std::max(size.width(), size.height());
        if (longer > backdrop::kMaxSourceSize) {
            reader.setScaledSize(size.scaled(backdrop::kMaxSourceSize, backdrop::kMaxSourceSize, Qt::KeepAspectRatio));
        }
    }
    QImage image = reader.read();
    if (image.isNull()) {
        why = reader.errorString();
        return nullptr;
    }
    if (std::max(image.width(), image.height()) > backdrop::kMaxSourceSize) { // (a format that cannot scale in its decode)
        image = image.scaled(backdrop::kMaxSourceSize, backdrop::kMaxSourceSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    image = image.convertToFormat(QImage::Format_RGBA8888);
    auto out = std::make_shared<DecodedImage>();
    out->width = static_cast<uint32_t>(image.width());
    out->height = static_cast<uint32_t>(image.height());
    out->pixels.resize(static_cast<std::size_t>(out->width) * out->height * 4u);
    const std::size_t rowBytes = static_cast<std::size_t>(out->width) * 4u;
    for (int y = 0; y < image.height(); ++y) {
        std::memcpy(out->pixels.data() + static_cast<std::size_t>(y) * rowBytes, image.constScanLine(y), rowBytes);
    }
    return out;
}

/// What one decode job made.
struct BackdropJobResult {
    QString         path;
    float           blur = 0.0f;
    DecodedImagePtr source;
    DecodedImagePtr working;
    QString         why; // the file could not be read
};

BackdropJobResult runBackdropJob(const QString& path, float blur, DecodedImagePtr source) {
    BackdropJobResult result;
    result.path = path;
    result.blur = blur;
    if (!source) {
        source = decodeBackdropFile(path, result.why);
    }
    if (source) {
        result.source = source;
        result.working = backdrop::workingImage(source, blur);
    }
    return result;
}

} // namespace

QString VulkanWindow::backdropImage() const {
    return m_deferred.backdropImagePath;
}

void VulkanWindow::setBackdropImage(const QString& path) {
    if (path == m_deferred.backdropImagePath) {
        return;
    }
    m_deferred.backdropImagePath = path;
    m_backdrop.failedPath.clear(); // (a file chosen again is tried again)
    syncBackdropImage();
}

bool VulkanWindow::backdropWanted() const {
    return m_deferred.lighting.backdropMode == kBackdropImage && !m_deferred.backdropImagePath.isEmpty() &&
           m_deferred.backdropImagePath != m_backdrop.failedPath;
}

void VulkanWindow::syncBackdropImage() {
    if (!m_renderer) {
        return; // (the renderer's init syncs: initializeVulkan)
    }
    BackdropState& b = m_backdrop;
    if (!backdropWanted()) {
        if (b.shownOnRenderer) {
            m_renderer->setBackdropImage(nullptr); // (the texture's memory back while no picture is shown)
            b.shownOnRenderer = false;
            requestUpdate();
        }
        return;
    }
    const QString path = m_deferred.backdropImagePath;
    const float   blur = m_deferred.lighting.backdropImageBlur;
    if (b.working && b.workingPath == path && b.workingBlur == blur) {
        try {
            m_renderer->setBackdropImage(b.working); // (the same image again changes nothing)
        } catch (const VulkanError& e) {
            failDevice("Backdrop upload", e);
            return;
        }
        b.shownOnRenderer = true;
        requestUpdate();
        return;
    }
    if (b.jobRunning) {
        return; // (the job's end syncs again, with the dials as they are then)
    }
    b.jobRunning = true;
    ++m_environmentBakesInFlight; // (a scripted picture waits for the backdrop as for a panorama)
    const DecodedImagePtr cached = b.sourcePath == path ? b.source : nullptr;
    auto* watcher = new QFutureWatcher<BackdropJobResult>(this);
    connect(watcher, &QFutureWatcher<BackdropJobResult>::finished, this, [this, watcher]() {
        watcher->deleteLater();
        --m_environmentBakesInFlight;
        BackdropState& state = m_backdrop;
        state.jobRunning = false;
        BackdropJobResult result = watcher->result();
        if (result.source) {
            state.source = result.source;
            state.sourcePath = result.path;
            state.working = result.working;
            state.workingPath = result.path;
            state.workingBlur = result.blur;
        } else {
            qWarning().noquote() << "[backdrop] could not read" << result.path << "-" << result.why;
            state.failedPath = result.path;
            if (result.path == m_deferred.backdropImagePath) {
                emit backdropImageFailed(result.path, result.why);
            }
        }
        syncBackdropImage(); // the dials may have moved meanwhile: apply, or start the next job
    });
    watcher->setFuture(QtConcurrent::run([path, blur, cached]() { return runBackdropJob(path, blur, cached); }));
}

DecodedImagePtr VulkanWindow::backdropWorkingNow() {
    if (!backdropWanted()) {
        return nullptr;
    }
    BackdropState& b = m_backdrop;
    const QString  path = m_deferred.backdropImagePath;
    const float    blur = m_deferred.lighting.backdropImageBlur;
    if (b.working && b.workingPath == path && b.workingBlur == blur) {
        return b.working;
    }
    // (The worker has not caught up — a render started right after a pick: made here, at once,
    // and kept, so the job that lands later changes nothing.)
    BackdropJobResult result = runBackdropJob(path, blur, b.sourcePath == path ? b.source : nullptr);
    if (!result.source) {
        return nullptr;
    }
    b.source = result.source;
    b.sourcePath = path;
    b.working = result.working;
    b.workingPath = path;
    b.workingBlur = blur;
    return b.working;
}

// --- The scripted test (tools/ikscripts/README.md) -----------------------------------------------

void VulkanWindow::scriptBackdrop(const QStringList& w, const QString& line) {
    // backdrop <file> | none: the Environment tab's backdrop pick, as the tab makes it — the
    // picture and the Image mode, one undo entry (a relative path resolves like `texture`'s; a
    // file name alone is looked up in the libraries' Backdrops folders). `none` leaves the Image mode
    // and forgets the picture. Every dial is a `light` line (backdropImageFit, backdropImageZoom …).
    if (w.size() < 2) {
        return;
    }
    const LightingSettings before = m_deferred.lighting;
    const QString          beforePath = m_deferred.backdropImagePath;
    const QString          what = line.section(QLatin1Char(' '), 1).trimmed();
    LightingSettings       lighting = before;
    if (what.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0) {
        lighting.backdropMode = kBackdropOff;
        setBackdropImage(QString());
    } else {
        QString file = m_script->assetPath(what);
        if (!QFileInfo::exists(file)) {
            file = LibraryPaths::backdropNamed(QFileInfo(what).fileName());
        }
        if (file.isEmpty()) {
            // (A FAILURE, as a line that finds no widget is: the script's next lines would be
            // looking at no backdrop.)
            scriptdetail::say("[ikscript]   backdrop: no picture '%s' FAILED\n", qPrintable(what));
            ++m_script->failures;
            return;
        }
        lighting.backdropMode = kBackdropImage;
        setBackdropImage(file);
    }
    setLightingSettings(lighting);
    registerLightingUndo(before, beforePath);
    emit lightingRestored(m_deferred.lighting);              // the Environment tab follows,
    emit backdropImageRestored(m_deferred.backdropImagePath); // its Picture field with it
}

bool VulkanWindow::scriptBackdropMetric(const QString& name, double& value) const {
    const QString key = name.mid(static_cast<int>(std::strlen("backdrop."))).toLower();
    if (key == QLatin1String("on")) { // the frame shows the image or the color backdrop
        value = (m_renderer && m_renderer->frameBackdropShown()) ? 1.0 : 0.0;
    } else if (key == QLatin1String("image")) { // a picture is chosen
        value = m_deferred.backdropImagePath.isEmpty() ? 0.0 : 1.0;
    } else if (key == QLatin1String("mode")) {
        value = m_deferred.lighting.backdropMode;
    } else if (key == QLatin1String("width") || key == QLatin1String("height")) { // the working image's size
        const DecodedImagePtr& working = m_backdrop.working;
        value = !working ? 0.0 : static_cast<double>(key == QLatin1String("width") ? working->width : working->height);
    } else if (key == QLatin1String("failed")) { // the chosen picture could not be read
        value = (!m_backdrop.failedPath.isEmpty() && m_backdrop.failedPath == m_deferred.backdropImagePath) ? 1.0 : 0.0;
    } else {
        return false;
    }
    return true;
}

} // namespace pose
