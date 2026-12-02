// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_toon.cpp
 * @brief THE CARTOON RENDERER, the window's side (a translation unit of VulkanWindow): its
 *        settings as a remembered, undoable part of the scene, the CARTOON MAPS made off the
 *        GUI thread (scene/toonmap.h), a Cartoon render made by the viewport's own renderer,
 *        and the scripted test's `toon` command.
 *
 * The renderer itself is the viewport's — the "Cartoon Shaded" mode's passes (scene/
 * toonsettings.h has the model; mesh.frag's mode 5, toonedge.frag, toonline.frag) — so a Cartoon
 * render needs no engine and no scene description: VulkanRenderer::renderCartoon draws the live
 * scene offscreen, at the picture's size, supersampled, and this file hands the pixels to the
 * render side (render/renderscene.h: CartoonPicture) the way a render engine's are handed.
 */

#include "vulkanwindow.h"

#include "ikscript.h"
#include "renderscene.h"
#include "scene.h"
#include "modeldata.h" // DecodedImage
#include "toonmap.h"
#include "toonsettings.h"
#include "vulkancommon.h" // VulkanError
#include "vulkanrenderer.h"

#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QImage>
#include <QtConcurrent>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <utility>
#include <vector>

namespace pose {

namespace {

/// A Cartoon render is drawn at twice its size each way and averaged down, unless told otherwise
/// (POSESTUDIO_CARTOON_SUPERSAMPLE=<1..4>: the measuring lever).
int cartoonSupersample() {
    bool      ok = false;
    const int asked = qEnvironmentVariableIntValue("POSESTUDIO_CARTOON_SUPERSAMPLE", &ok);
    return ok ? std::clamp(asked, 1, 4) : 2;
}

// THE CARTOON MAPS. What the settings ask of a cartoon map (the eye flag is each map's own).
ToonMapOptions toonMapOptionsOf(const ToonSettings& toon) {
    ToonMapOptions options;
    options.colorMerge = toon.colorMerge;
    options.boldFeatures = toon.boldFeatures;
    // (The iris's set color: the settings hold it linear, a map is made of display values.)
    const auto toDisplay = [](float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f; };
    options.irisCustom = toon.irisCustom;
    options.irisColor[0] = toDisplay(toon.irisColor.x);
    options.irisColor[1] = toDisplay(toon.irisColor.y);
    options.irisColor[2] = toDisplay(toon.irisColor.z);
    return options;
}

// A batch: each wanted map made (null where none could be), and the settings they were made with.
struct ToonMapBatch {
    std::vector<ToonMapOf> maps;
    ToonMapOptions         options;
    double                 seconds = 0.0;
};

/// Makes each of the @p wanted cartoon maps, one after the other (each bake runs across the
/// cores itself, and a map in the making holds a hundred megabytes: side by side they would hold
/// that many times over). Touches nothing but the images: safe on a worker thread.
ToonMapBatch makeToonMaps(std::vector<ToonMapOf> wanted, const ToonMapOptions& options) {
    ToonMapBatch  batch;
    QElapsedTimer clock;
    clock.start();
    batch.options = options;
    batch.maps = std::move(wanted);
    for (ToonMapOf& one : batch.maps) {
        try {
            ToonMapOptions own = options;
            own.eye = one.eye;
            one.map = makeToonMap(*one.source, own, one.parts.empty() ? nullptr : &one.parts);
        } catch (const std::exception& e) {
            // (Out of memory on a huge map: that zone keeps the map as painted — recorded as
            // tried, so it is not asked for again at every frame.)
            qWarning() << "[cartoon] a cartoon map could not be made:" << e.what();
        }
    }
    batch.seconds = static_cast<double>(clock.nsecsElapsed()) * 1.0e-9;
    return batch;
}

bool toonMapTrace() {
    static const bool on = qEnvironmentVariableIsSet("POSESTUDIO_TOON_MAP_TRACE");
    return on;
}

} // namespace

int VulkanWindow::toonMapsPending() const {
    if (!m_renderer || !m_renderer->scene().isCartoon()) {
        return 0;
    }
    // (A map in the making is still among the scene's wanted ones until it is bound — but one
    // being made with settings the dial has since left is not: it counts all the same.)
    const int waiting = static_cast<int>(m_renderer->scene().toonMapSources(toonMapOptionsOf(m_deferred.toon)).size());
    return std::max(waiting, m_toonMapWatcher != nullptr ? m_toonMapsInMaking : 0);
}

void VulkanWindow::syncToonMaps() {
    if (!m_renderer || m_toonMapWatcher != nullptr || !m_renderer->scene().isCartoon()) {
        return; // (one batch at a time: what changed meanwhile is the next batch's)
    }
    const ToonMapOptions         options = toonMapOptionsOf(m_deferred.toon);
    const std::vector<ToonMapOf> wanted = m_renderer->scene().toonMapSources(options);
    if (wanted.empty()) {
        return;
    }
    // ONE MAP A BATCH, THE LARGEST FIRST: a map takes most of a second and a character has a
    // dozen, so made as one batch the whole figure stood in her photographed textures for
    // seconds and then changed at once. One at a time each is bound as it lands — her skin
    // first (the large maps are what is seen), her teeth and nails last — and a Color Merge
    // moved meanwhile is picked up after one map, not after twelve.
    const auto texels = [](const ToonMapOf& one) { return static_cast<std::uint64_t>(one.source->width) * one.source->height; };
    const std::vector<ToonMapOf> sources = {
        *std::max_element(wanted.begin(), wanted.end(), [&](const ToonMapOf& a, const ToonMapOf& b) { return texels(a) < texels(b); })};
    auto* watcher = new QFutureWatcher<ToonMapBatch>(this);
    m_toonMapWatcher = watcher;
    m_toonMapsInMaking = static_cast<int>(sources.size());
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher]() { finishToonMaps(watcher); });
    // The task holds the images by shared_ptr and touches no window or renderer state, so it is
    // safe whatever happens to either before it ends.
    watcher->setFuture(QtConcurrent::run([sources, options]() { return makeToonMaps(sources, options); }));
}

void VulkanWindow::finishToonMaps(QObject* finished) {
    if (finished != m_toonMapWatcher) {
        return; // (already taken in by makeToonMapsNow)
    }
    auto* watcher = static_cast<QFutureWatcher<ToonMapBatch>*>(finished);
    m_toonMapWatcher = nullptr;
    m_toonMapsInMaking = 0;
    watcher->deleteLater();
    ToonMapBatch batch;
    try {
        batch = watcher->result();
    } catch (...) {
        qWarning() << "[cartoon] the cartoon maps could not be made";
        return;
    }
    if (!m_renderer) {
        return; // (the renderer went meanwhile: its meshes with it)
    }
    try {
        // Bound to every mesh that still shows the image a map was made of — one whose base
        // color changed meanwhile is simply not among them, and is asked for again below. A
        // batch made with settings the dial has since left is bound all the same: it is nearer
        // than what shows, and the next batch is on its way.
        const int taken = m_renderer->scene().setToonMaps(batch.maps, batch.options);
        if (toonMapTrace()) {
            const DecodedImage* first = batch.maps.empty() ? nullptr : batch.maps.front().source.get();
            std::fprintf(stderr, "[ikscript]   [cartoon] %d cartoon map(s) made in %.2f s (%u x %u), bound to %d zone(s)\n",
                         static_cast<int>(batch.maps.size()), batch.seconds, first != nullptr ? first->width : 0u,
                         first != nullptr ? first->height : 0u, taken);
            std::fflush(stderr);
        }
    } catch (const VulkanError& e) {
        failDevice("Cartoon map upload", e);
        return;
    }
    requestUpdate(); // the frame shows them — and asks for what is still missing (syncToonMaps)
}

void VulkanWindow::makeToonMapsNow() {
    if (!m_renderer) {
        return;
    }
    // A batch in the making is waited for and taken in here (its finished signal, queued, then
    // finds it gone).
    if (m_toonMapWatcher != nullptr) {
        auto* watcher = static_cast<QFutureWatcher<ToonMapBatch>*>(m_toonMapWatcher);
        watcher->waitForFinished();
        finishToonMaps(watcher);
    }
    if (!m_renderer) {
        return; // (a failed upload took the renderer down)
    }
    const ToonMapOptions         options = toonMapOptionsOf(m_deferred.toon);
    const std::vector<ToonMapOf> sources = m_renderer->scene().toonMapSources(options);
    if (sources.empty()) {
        return;
    }
    const ToonMapBatch batch = makeToonMaps(sources, options);
    try {
        const int taken = m_renderer->scene().setToonMaps(batch.maps, batch.options);
        if (toonMapTrace()) {
            std::fprintf(stderr, "[ikscript]   [cartoon] %d cartoon map(s) made in %.2f s (waited for), bound to %d zone(s)\n",
                         static_cast<int>(batch.maps.size()), batch.seconds, taken);
            std::fflush(stderr);
        }
    } catch (const VulkanError& e) {
        failDevice("Cartoon map upload", e);
    }
}

void VulkanWindow::setToonSettings(const ToonSettings& settings) {
    m_deferred.toon = clampedToonSettings(settings); // remembered: applies before first expose / after a device loss
    const ToonSettings& toon = m_deferred.toon;
    withRenderer([&toon](VulkanRenderer& r) { r.scene().setToonSettings(toon); });
}

void VulkanWindow::registerToonUndo(const ToonSettings& preEdit) {
    UndoEntry entry;
    entry.kind = UndoEntry::Kind::Toon;
    entry.toon = preEdit;
    m_undoStack.push_back(std::move(entry));
    m_redoStack.clear();
    markProjectDirty(); // the cartoon settings are part of the document
}

bool VulkanWindow::renderCartoon(int width, int height, bool transparent, CartoonPicture& out, QString* error) {
    const auto fail = [&](const QString& why) {
        if (error != nullptr) {
            *error = why;
        }
        return false;
    };
    if (!m_renderer) {
        return fail(tr("The viewport is not ready to be rendered yet."));
    }
    if (vrModeActive()) {
        return fail(tr("Leave VR Mode to make a Cartoon render."));
    }
    // The picture is of the pose as it RESTS: a settle or a fall still running is landed first
    // (as a pose save lands it); a drag in flight keeps the pose it has.
    if (!dragInFlight()) {
        closeOpenPoseEdits();
    }
    width = std::clamp(width, 16, 16384);
    height = std::clamp(height, 16, 16384);
    // The picture is of the textures as the settings draw them: the cartoon maps the scene lacks
    // are made first (in another shade mode none has been made yet).
    makeToonMapsNow();
    if (!m_renderer) {
        return fail(tr("The viewport is not ready to be rendered yet."));
    }
    QElapsedTimer               clock;
    VulkanRenderer::CartoonImage image;
    clock.start();
    try {
        if (!m_renderer->renderCartoon(static_cast<uint32_t>(width), static_cast<uint32_t>(height), cartoonSupersample(),
                                       transparent, image)) {
            return fail(tr("There is nothing to render."));
        }
    } catch (const VulkanError& e) {
        // (The device is as it was: the targets of a picture it could not hold are gone again.)
        requestUpdate();
        return fail(tr("The graphics device could not draw a picture of this size (%1).").arg(QString::fromUtf8(e.what())));
    }
    out.width = static_cast<int>(image.width);
    out.height = static_cast<int>(image.height);
    out.supersample = image.supersample;
    out.transparent = transparent;
    out.seconds = static_cast<double>(clock.nsecsElapsed()) * 1.0e-9;
    out.linear = std::move(image.rgba);
    requestUpdate(); // (the viewport's own frame again: its frame slot was the picture's meanwhile)
    return true;
}

// The scripted in-app test's `toon` (tools/ikscripts/README.md): the Cartoon tab's settings, set
// as the tab sets them (no undo entry; the tab is told, so a `uishot` shows them).
//   toon <key> <value>          a scalar, in the TAB's units (a percentage, steps, pixels)
//   toon <color key> <r> <g> <b> a color, as display (sRGB) values 0..1
//   toon style <index | name>    one of the styles
//   toon lines <0|1>, toon paper <0|1>, toon pattern <0|1|2|3>
//   toon undo                    registers what the settings were before the script's last
//                                `toon` line as one undo entry (the tab's gesture end)
void VulkanWindow::scriptToon(const QStringList& w) {
    const auto say = [](const QString& text) {
        std::fprintf(stderr, "[ikscript]   toon: %s\n", qPrintable(text));
        std::fflush(stderr);
    };
    if (w.size() < 2) {
        return;
    }
    const QString  key = w[1];
    const QString  lower = key.toLower();
    ToonSettings   toon = m_deferred.toon;
    const ToonSettings before = toon;
    const auto     fromDisplay = [](float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
    if (lower == QLatin1String("undo")) {
        registerToonUndo(m_script->toonBefore);
        return;
    }
    if (lower == QLatin1String("style") && w.size() > 2) {
        bool ok = false;
        int  index = w[2].toInt(&ok);
        if (!ok) {
            index = -1;
            const QString name = QStringList(w.mid(2)).join(QLatin1Char(' '));
            for (int i = 0; i < kToonPresetCount; ++i) {
                if (name.compare(QLatin1String(kToonPresetNames[i]), Qt::CaseInsensitive) == 0) {
                    index = i;
                }
            }
        }
        if (index < 0 || index >= kToonPresetCount) {
            say(QStringLiteral("no style '%1'").arg(w[2]));
            return;
        }
        toon = toonStyle(index, toon);
    } else if (lower == QLatin1String("lines") && w.size() > 2) {
        toon.lines = w[2].toInt() != 0;
    } else if (lower == QLatin1String("iris") && w.size() > 2) {
        toon.irisCustom = w[2].toInt() != 0;
    } else if (lower == QLatin1String("paper") && w.size() == 3) {
        toon.paperBackground = w[2].toInt() != 0;
    } else if (lower == QLatin1String("pattern") && w.size() > 2) {
        toon.pattern = w[2].toInt();
    } else if (const ToonColor* color = toonColor(key.toStdString()); color != nullptr && w.size() > 4) {
        toon.*color->member = glm::vec3(fromDisplay(w[2].toFloat()), fromDisplay(w[3].toFloat()), fromDisplay(w[4].toFloat()));
    } else if (const ToonField* field = toonField(key.toStdString()); field != nullptr && w.size() > 2) {
        toon.*field->member = w[2].toFloat() / field->display;
    } else {
        say(QStringLiteral("unknown setting '%1'").arg(key));
        return;
    }
    m_script->toonBefore = before;
    setToonSettings(toon);
    emit toonRestored(m_deferred.toon); // (the tab follows)
}

/// `toon.<key>` (a scalar in the tab's units), `toon.<color key>.<r|g|b>` (display values),
/// `toon.lines`, `toon.paper`, `toon.pattern`, `toon.style` (the style the settings equal, -1 =
/// none), `toon.mapspending`, and `toon.eyezones` (how many zones of the scene's models are drawn
/// as an eyeball's surfaces: Mesh::isEyeSurface).
bool VulkanWindow::scriptToonMetric(const QString& name, double& value) const {
    const QStringList   parts = name.split(QLatin1Char('.'));
    const ToonSettings& toon = m_deferred.toon;
    if (parts.size() < 2) {
        return false;
    }
    const QString key = parts[1];
    const QString lower = key.toLower();
    if (lower == QLatin1String("mapspending")) {
        // toon.mapspending: the base color maps still waiting for their cartoon map (0 once the
        // Cartoon Shaded mode shows every texture as the settings say).
        value = toonMapsPending();
    } else if (lower == QLatin1String("eyezones")) {
        value = m_renderer ? m_renderer->scene().eyeSurfaceCount() : 0;
    } else if (lower == QLatin1String("lines")) {
        value = toon.lines ? 1.0 : 0.0;
    } else if (lower == QLatin1String("iris")) {
        value = toon.irisCustom ? 1.0 : 0.0;
    } else if (lower == QLatin1String("paper") && parts.size() == 2) {
        value = toon.paperBackground ? 1.0 : 0.0;
    } else if (lower == QLatin1String("pattern")) {
        value = toon.pattern;
    } else if (lower == QLatin1String("style")) {
        value = toonPresetOf(toon);
    } else if (const ToonColor* color = toonColor(key.toStdString()); color != nullptr && parts.size() > 2) {
        const auto      toDisplay = [](float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f; };
        const glm::vec3 c = toon.*color->member;
        const QString   channel = parts[2].toLower();
        value = toDisplay(channel == QLatin1String("r") ? c.x : channel == QLatin1String("g") ? c.y : c.z);
    } else if (const ToonField* field = toonField(key.toStdString()); field != nullptr) {
        value = static_cast<double>(toon.*field->member) * field->display;
    } else {
        return false;
    }
    return true;
}

// The scripted test's `render <name> cartoon [<width> <height>] [transparent]`: a Cartoon render
// of the scene as it stands, saved as render/<name>.png — the path the Render window takes with
// its Engine on Cartoon — and read by the render metrics (render.ok / .seconds / .mean /
// .covered, `probe`).
void VulkanWindow::scriptRenderCartoon(const QStringList& words) {
    IkScript& s = *m_script;
    const auto note = [](const QString& text) {
        std::fprintf(stderr, "[ikscript]   render: %s\n", qPrintable(text));
        std::fflush(stderr);
    };
    const QSize  pixels = pixelExtent();
    int          width = pixels.width() & ~1;
    int          height = pixels.height() & ~1;
    bool         transparent = false;
    QVector<int> numbers;
    for (int i = 2; i < words.size(); ++i) {
        bool      isNumber = false;
        const int value = words[i].toInt(&isNumber);
        if (isNumber) {
            numbers.push_back(value);
        } else if (words[i].compare(QLatin1String("transparent"), Qt::CaseInsensitive) == 0) {
            transparent = true;
        }
    }
    if (numbers.size() >= 2) {
        width = numbers[0];
        height = numbers[1];
    }
    CartoonPicture picture;
    QString        error;
    if (!renderCartoon(width, height, transparent, picture, &error)) {
        note(QStringLiteral("cartoon: %1").arg(error));
        return;
    }
    // The picture as displayed: the sRGB curve (the cartoon renderer's colors are display-referred:
    // no tonemap), straight alpha for a transparent one.
    QImage image(picture.width, picture.height, QImage::Format_RGBA8888);
    const auto toByte = [](float linear) {
        const float c = std::clamp(linear, 0.0f, 1.0f);
        const float d = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
        return static_cast<uchar>(std::lround(std::clamp(d, 0.0f, 1.0f) * 255.0f));
    };
    for (int y = 0; y < picture.height; ++y) {
        const float* in = picture.linear.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(picture.width) * 4u;
        uchar*       out = image.scanLine(y);
        for (int x = 0; x < picture.width; ++x, in += 4, out += 4) {
            const float alpha = transparent ? std::clamp(in[3], 0.0f, 1.0f) : 1.0f;
            const float inv = (transparent && alpha > 1.0e-4f) ? 1.0f / alpha : 1.0f;
            out[0] = toByte(in[0] * inv);
            out[1] = toByte(in[1] * inv);
            out[2] = toByte(in[2] * inv);
            out[3] = static_cast<uchar>(std::lround(alpha * 255.0f));
        }
    }
    QDir(s.outDir).mkpath(QStringLiteral("render"));
    const QString path = QDir(s.outDir).filePath(QStringLiteral("render/") + words[1] + QStringLiteral(".png"));
    if (!image.save(path)) {
        note(QStringLiteral("could not save %1").arg(path));
        return;
    }
    const QRgb corner = image.pixel(0, 0);
    double     sum = 0.0;
    qint64     covered = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QRgb p = image.pixel(x, y);
            sum += (qRed(p) + qGreen(p) + qBlue(p)) / 3.0;
            if (qAbs(qRed(p) - qRed(corner)) + qAbs(qGreen(p) - qGreen(corner)) + qAbs(qBlue(p) - qBlue(corner)) +
                    qAbs(qAlpha(p) - qAlpha(corner)) > 12) {
                ++covered;
            }
        }
    }
    const double count = static_cast<double>(image.width()) * image.height();
    s.renderOk = 1.0;
    s.renderSeconds = picture.seconds;
    s.renderMean = sum / count;
    s.renderCovered = 100.0 * static_cast<double>(covered) / count;
    s.renderImage = image;
    note(QStringLiteral("cartoon %1 x %2 at %3x: %4 s, mean %5, covered %6 % -> %7")
             .arg(picture.width)
             .arg(picture.height)
             .arg(picture.supersample)
             .arg(picture.seconds, 0, 'f', 2)
             .arg(s.renderMean, 0, 'f', 1)
             .arg(s.renderCovered, 0, 'f', 1)
             .arg(path));
}

} // namespace pose
