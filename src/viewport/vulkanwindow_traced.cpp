// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_traced.cpp
 * @brief THE RENDERED VIEWPORT MODE (the shade-mode table's `pathTraced` row): the scene path
 *        traced by the render engine, in the viewport, kept in step with what the user does.
 *        (A TU of VulkanWindow — see vulkanwindow.h for the class and its other TUs.)
 *
 * The engine (render/renderengineapi.h) renders INTERACTIVELY on an instance of its own — coarse
 * at first, refined for as long as nothing changes, alive when its samples are done — and this
 * file tells it what changed, in the cheapest of three ways:
 *
 *   THE CAMERA   (an orbit, a dolly, a resize): the camera alone. The picture follows the view
 *                as a path tracer's does — coarse while it moves, sharp when it rests.
 *   THE LIGHTING (a light object moved or set, an Environment dial, another panorama): the
 *                lights, the environment and the floor's shadows — the geometry stays on the
 *                device. A light dragged in the viewport is path traced as it goes.
 *   THE SCENE    (a pose, a material, a model added or removed): everything, captured as a final
 *                render captures it (captureRenderScene). WHILE A POSE IS BEING CHANGED the
 *                viewport shows the rasterized PBR shading instead — a drag runs at sixty poses
 *                a second, and each would be a scene to rebuild — and the path-traced picture
 *                comes back a moment after the pose rests. A scene is sent only once the engine
 *                has taken the last one in, and the maps a capture composites (a zone's overlays
 *                painted in) are kept for the next, so a new pose hands the engine the textures
 *                it already has.
 *
 * WHICH of the three is read off SIGNATURES of the live scene, compared with what the engine was
 * last sent — once per rendered frame (every change requests one) and on a timer that also polls
 * the engine: no gesture has to remember this mode. An update is not sent before the picture of
 * the last one has been shown (Status::updatesShown), so every step of a navigation is seen.
 *
 * THE DESCRIPTIONS' MEMORY: the engine borrows what a description points at until it has taken
 * a newer one in (Engine::update). Each description sent is HELD here with the version it
 * becomes, and let go once the engine reports a later version of its kind.
 *
 * A final render (Render → Render Image) has the device to itself: this mode's render is paused
 * while one runs (RenderSession::activity) and the viewport shows the PBR shading meanwhile.
 */

#include "vulkanwindow.h"

#include "renderengineapi.h"
#include "renderenginelibrary.h"
#include "renderexport.h"
#include "renderscene.h"
#include "rendersession.h"
#include "scene/camera.h"
#include "scene/lightingsettings.h"
#include "scene/model.h"
#include "scene/scene.h"
#include "scene/scenelight.h"
#include "scene/shademode.h"
#include "rendering/vulkanrenderer.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QSize>
#include <QString>
#include <QTimer>

#include <algorithm>
#include <cstdio>
#include <deque>
#include <memory>
#include <utility>
#include <vector>

namespace pose {

namespace {

constexpr int kPollMs = 33;        // the engine is asked for its picture thirty times a second
constexpr int kSceneSettleMs = 180; // a changed scene is sent once it has stood still this long
constexpr int kDefaultSamples = 128; // (POSESTUDIO_TRACED_SAMPLES overrides)

/// POSESTUDIO_TRACED_TRACE=1 prints, for every description sent to the engine, how long its first
/// picture took to arrive and how long the finished one did — the mode's latency, measured.
const bool kTracedTrace = qEnvironmentVariableIsSet("POSESTUDIO_TRACED_TRACE");

/// What of a model a path-traced picture depends on.
struct ModelSignature {
    const Model*  model = nullptr;
    std::uint64_t pose = 0;      // Armature::skinVersion
    std::uint64_t materials = 0; // Model::materialRevision
    glm::mat4     transform{1.0f};
    bool operator==(const ModelSignature& o) const {
        return model == o.model && pose == o.pose && materials == o.materials && transform == o.transform;
    }
};
struct SceneSignature {
    std::vector<ModelSignature> models;
    std::uint64_t               revision = 0;      // Scene::modelsRevision: which models those addresses are
    float                       subsurface = 0.0f; // (the Subsurface dial is a material's, to a renderer)
    /// An IMAGE or a COLOR BACKDROP is shown (VulkanRenderer::frameBackdropShown): the engine then renders
    /// over nothing, its floor's shadow kept as coverage, and the picture is laid over the
    /// backdrop in the scene pass. The film's transparency is the engine's whole scene's
    /// (scenebuilder.cpp sets it in a build), so a change of it is a scene update.
    bool                        overBackdrop = false;
    bool operator==(const SceneSignature& o) const {
        return models == o.models && revision == o.revision && subsurface == o.subsurface && overBackdrop == o.overBackdrop;
    }
};
struct LightingSignature {
    LightingSettings        dials; // (as a render reads them: renderLightingDials)
    std::vector<SceneLight> lights;
    Headlamp                headlamp;                    // the camera's headlamp (headlamp.h) …
    glm::vec3               headlampToward{0.0f, 0.0f, 1.0f}; // … and the way to it, while it is lit
    QString                 environment;
    float                   environmentScale = 1.0f;
    bool operator==(const LightingSignature& o) const {
        return dials == o.dials && lights == o.lights && headlamp == o.headlamp && headlampToward == o.headlampToward &&
               environment == o.environment && environmentScale == o.environmentScale;
    }
};
struct CameraSignature {
    glm::mat4 view{1.0f};
    glm::mat4 projection{1.0f};
    Camera::Aperture aperture; // a scene camera's depth of field, which the projection does not hold
    int       width = 0;
    int       height = 0;
    bool operator==(const CameraSignature& o) const {
        return view == o.view && projection == o.projection && aperture == o.aperture && width == o.width &&
               height == o.height;
    }
};

/// A description sent to the engine, held until the engine has let go of it.
struct HeldScene {
    std::uint64_t                      version = 0;
    std::shared_ptr<RenderSceneHolder> scene;
};

} // namespace

struct VulkanWindow::TracedState {
    std::unique_ptr<RenderEngineInstance> engine;
    bool                                  started = false; // the engine's interactive render runs
    bool                                  paused = false;  // … but a final render has the device
    QTimer                                poll;

    // What the engine was last sent.
    SceneSignature    sentScene;
    LightingSignature sentLighting;
    CameraSignature   sentCamera;
    std::uint64_t     updatesSent = 0;      // update() calls so far (Status::updatesShown counts the same)
    std::uint64_t     sceneVersion = 0;     // the version the last SCENE description becomes …
    std::uint64_t     sceneUpdate = 0;      // … and the update count it was sent at
    int               scenesSent = 0;       // scene descriptions sent so far (the first included)
    int               lightingsSent = 0;    // … and lighting-only ones
    std::deque<HeldScene> scenes;           // descriptions the engine may still read: the scenes,
    std::deque<HeldScene> lightings;        // … and the lighting-only ones
    /// The maps the last capture composited for the engine (a zone's overlays painted in), KEPT
    /// from capture to capture: a new pose changes no map, and handed the SAME image again the
    /// engine does not load it again — where a fresh composite at a fresh address was a 4K
    /// texture painted and uploaded anew at every pose. What a capture did not ask for goes.
    OverlayBake composites;

    // A changed scene waiting to stand still.
    SceneSignature pendingScene;
    bool           scenePending = false;
    QElapsedTimer  sceneChangedAt;

    // The picture (the engine writes it straight into the renderer's buffer: beginTracedImage).
    std::uint64_t      imageVersion = 0;
    int                shownWidth = 0; // the size of the picture the renderer was last handed
    int                shownHeight = 0;
    renderapi::Status  status;
    QByteArray         deviceId;
    QString            lastStatusText;

    // The trace's stopwatch (kTracedTrace): the last description sent, and when.
    QElapsedTimer traceClock;
    const char*   traceKind = nullptr;
    std::uint64_t traceUpdate = 0;      // the update count it was sent at
    std::uint64_t traceImageAtSend = 0; // the engine's image version then
    bool          traceShown = false;   // its first picture has been reported

    void mark(const char* kind) {
        if (kTracedTrace) {
            traceKind = kind;
            traceUpdate = updatesSent;
            traceImageAtSend = status.imageVersion;
            traceShown = false;
            traceClock.restart();
        }
    }
};

void VulkanWindow::TracedStateDeleter::operator()(TracedState* state) const {
    delete state;
}

namespace {

renderapi::Settings tracedSettings(const QByteArray& deviceId, const QSize& pixels, float exposure, bool overBackdrop) {
    renderapi::Settings settings;
    // (Over an image backdrop: rendered over nothing, the floor's shadow as coverage — a final
    // render's composite asks the same: rendersession.cpp.)
    settings.transparentBackground = overBackdrop ? 1 : 0;
    settings.shadowAlpha = overBackdrop ? 1 : 0;
    settings.width = std::max(pixels.width(), 16);
    settings.height = std::max(pixels.height(), 16);
    bool      ok = false;
    const int samples = qEnvironmentVariableIntValue("POSESTUDIO_TRACED_SAMPLES", &ok);
    settings.samples = ok && samples > 0 ? samples : kDefaultSamples;
    settings.device = deviceId.isEmpty() ? nullptr : deviceId.constData();
    settings.denoise = qEnvironmentVariableIsSet("POSESTUDIO_TRACED_NO_DENOISE") ? 0 : 1;
    settings.exposure = exposure;
    settings.interactive = 1;
    return settings;
}

} // namespace

bool VulkanWindow::tracedModeWanted() const {
    return shadeModeAt(m_deferred.shadeMode).pathTraced;
}

bool VulkanWindow::tracedShown() const {
    return m_renderer && m_renderer->tracedShown();
}

void VulkanWindow::syncTracedMode() {
    const bool wanted = tracedModeWanted() && m_renderer != nullptr;
    if (wanted && !m_traced) {
        startTraced();
    } else if (!wanted && m_traced) {
        stopTraced(QString());
    }
}

void VulkanWindow::startTraced() {
    QString                               error;
    std::unique_ptr<RenderEngineInstance> engine = RenderSession::createEngine(&error);
    if (!engine) {
        // No engine in this copy, or one that will not load: say so, and stay in the PBR mode.
        const QString why = RenderSession::engineInstalled()
                                ? error
                                : tr("This copy of PoseStudio has no Cycles render engine, so the Rendered mode is not available.");
        setShadeMode(kDefaultShadeMode);
        emit tracedModeFailed(why);
        return;
    }
    m_traced.reset(new TracedState);
    TracedState& t = *m_traced;
    t.engine = std::move(engine);
    t.composites.kept = true;

    // The device the Render window was last told to use; the fastest found until it has been.
    QString device;
    if (const QString forced = qEnvironmentVariable("POSESTUDIO_TRACED_DEVICE"); !forced.isEmpty()) {
        for (const RenderDevice& candidate : RenderSession::devices()) {
            if (candidate.label().contains(forced, Qt::CaseInsensitive)) {
                device = candidate.id;
                break;
            }
        }
        if (forced.compare(QLatin1String("cpu"), Qt::CaseInsensitive) == 0) {
            device = QStringLiteral("CPU");
        }
    } else {
        device = preferredRenderDevice();
    }
    t.deviceId = device.toUtf8();

    t.poll.setInterval(kPollMs);
    connect(&t.poll, &QTimer::timeout, this, &VulkanWindow::tracedTick);
    t.poll.start();
    // A final render has the device to itself (see the file comment).
    connect(RenderSession::activity(), &RenderActivity::changed, this, &VulkanWindow::onRenderActivity, Qt::UniqueConnection);
    t.paused = RenderSession::activeRenders() > 0;
    requestUpdate();
}

void VulkanWindow::stopTraced(const QString& error) {
    if (!m_traced) {
        return;
    }
    TracedState& t = *m_traced;
    t.poll.stop();
    if (t.engine && t.engine->get() != nullptr) {
        // (Returns once the engine reads nothing of ours: at once while it renders, seconds while
        // it is still creating its device or taking a scene in — under the busy pointer.)
        QGuiApplication::setOverrideCursor(Qt::BusyCursor);
        t.engine->get()->cancel();
        QGuiApplication::restoreOverrideCursor();
    }
    m_traced.reset();
    if (m_renderer) {
        m_renderer->setTracedShown(false);
        m_renderer->clearTracedImage();
        requestUpdate();
    }
    emit tracedStatusChanged(QString());
    if (!error.isEmpty()) {
        setShadeMode(kDefaultShadeMode);
        emit tracedModeFailed(error);
    }
}

void VulkanWindow::onRenderActivity(int running) {
    if (!m_traced) {
        return;
    }
    TracedState& t = *m_traced;
    const bool   pause = running > 0;
    if (pause != t.paused) {
        t.paused = pause;
        if (t.started) {
            t.engine->get()->setPaused(pause ? 1 : 0);
        }
        requestUpdate();
    }
}

/// What the live scene is at one tick: the three signatures tracedTick compares with what the
/// engine was last sent, and what a description sent this tick is made with.
struct VulkanWindow::TracedNow {
    SceneSignature    scene;
    LightingSignature lighting;
    CameraSignature   camera;
    QSize             pixels;          // the viewport's size in pixels (16 a side at least here)
    float             exposure = 1.0f; // the Exposure dial
};

void VulkanWindow::tracedTick() {
    if (!m_traced || !m_renderer) {
        return;
    }
    const QSize pixels = pixelExtent();
    if (pixels.width() < 16 || pixels.height() < 16) {
        return; // (minimised)
    }
    TracedNow now;
    tracedReadNow(pixels, now);

    // A pose in the making (a drag, its settle, a fall, a dial being turned), a material being
    // scrubbed, VR Mode, a final render running: the rasterized shading shows, nothing is sent.
    const bool busy = m_ik.dragging || m_ik.settling || (m_fall.timer != nullptr && m_fall.timer->isActive()) ||
                      m_transformEdit || m_materialEdit || vrModeActive() || m_traced->paused;

    // (A step that stops the mode — the engine refused or failed: stopTraced — frees m_traced:
    // each such step is the tick's last.)
    if (!m_traced->started) {
        tracedStartFirst(now, busy);
        return;
    }
    if (!tracedPollEngine()) {
        return;
    }
    tracedReleaseHeld();
    if (!(now.scene == m_traced->sentScene)) {
        tracedSendScene(now, busy);
        return;
    }
    TracedState& t = *m_traced;
    t.scenePending = false;
    if (busy) {
        tracedShow(false);
        tracedAnnounce(t.paused ? tr("Rendered: paused while an image renders") : tr("Rendered: waiting for the pose"));
        return;
    }
    tracedSendLightingOrCamera(now);
    const bool sceneShown = tracedTakePicture(now);
    tracedReportLatency(sceneShown);
    tracedAnnounceProgress(sceneShown);
}

// --- What the scene is now ---
void VulkanWindow::tracedReadNow(const QSize& pixels, TracedNow& now) {
    Scene&          live = scene();
    SceneSignature& sceneNow = now.scene;
    for (std::size_t i = 0; i < live.modelCount(); ++i) {
        const Model* model = live.modelAt(i);
        if (model == nullptr || model->splats() != nullptr || model->hiddenInViewport()) {
            continue; // (a splat scene is not in a path-traced picture; nor what the Scene panel hides)
        }
        sceneNow.models.push_back({model, model->armature().skinVersion(), model->materialRevision(), model->transform()});
    }
    sceneNow.revision = live.modelsRevision();
    sceneNow.subsurface = live.lightingSettings().subsurface;
    sceneNow.overBackdrop = m_renderer->frameBackdropShown();
    LightingSignature& lightingNow = now.lighting;
    // (Only the dials a render READS: Specular, Rim, the shadow's Intensity and Reach, the
    // backdrop's Blur, the tonemap — the composite's own — change nothing in a path-traced
    // picture, and must not send it back to its first sample. renderexport.h: renderLightingDials.)
    lightingNow.dials = renderLightingDials(live.lightingSettings());
    lightingNow.lights = live.lights();
    // (The headlamp shines along the line of sight, so while it is lit a camera move is a
    // lighting update too: tracedSendLightingOrCamera sends both in one tick.)
    lightingNow.headlamp = live.headlamp();
    lightingNow.headlampToward = live.headlamp().lit ? headlampToward(m_renderer->camera().view()) : glm::vec3(0.0f, 0.0f, 1.0f);
    lightingNow.environment = m_appliedEnvironmentPath;
    lightingNow.environmentScale = m_appliedEnvironmentScale;
    CameraSignature& cameraNow = now.camera;
    cameraNow.view = m_renderer->camera().view();
    cameraNow.projection = m_renderer->camera().projection();
    cameraNow.aperture = m_renderer->camera().aperture();
    cameraNow.width = pixels.width();
    cameraNow.height = pixels.height();
    now.pixels = pixels;
    now.exposure = live.lightingSettings().exposure;
}

void VulkanWindow::tracedShow(bool shown) {
    if (m_renderer->tracedShown() != shown) {
        m_renderer->setTracedShown(shown);
        requestUpdate();
    }
}

void VulkanWindow::tracedAnnounce(const QString& text) {
    TracedState& t = *m_traced;
    if (text != t.lastStatusText) {
        t.lastStatusText = text;
        emit tracedStatusChanged(text);
    }
}

// --- The engine's first description ---
void VulkanWindow::tracedStartFirst(const TracedNow& now, bool busy) {
    TracedState&       t = *m_traced;
    renderapi::Engine* engine = t.engine->get();
    tracedShow(false);
    if (busy) {
        return;
    }
    std::shared_ptr<RenderSceneHolder> captured = captureRenderSceneWith(t.composites);
    if (!captured) {
        return;
    }
    const renderapi::Settings settings = tracedSettings(t.deviceId, now.pixels, now.exposure, now.scene.overBackdrop);
    if (!engine->start(captured->scene(), settings)) {
        renderapi::Status status;
        engine->status(status);
        stopTraced(QString::fromUtf8(status.error));
        return;
    }
    t.started = true;
    t.updatesSent = 0;
    t.scenesSent = 1;
    t.sceneVersion = 1;
    t.sceneUpdate = 0;
    t.scenes.push_back({1, std::move(captured)});
    t.sentScene = now.scene;
    t.sentLighting = now.lighting;
    t.sentCamera = now.camera;
    t.scenePending = false;
    t.mark("the first scene");
    tracedAnnounce(tr("Rendered: starting…"));
}

// --- The engine's state ---
bool VulkanWindow::tracedPollEngine() {
    TracedState& t = *m_traced;
    t.engine->get()->status(t.status);
    if (t.status.state == renderapi::State::Failed) {
        stopTraced(QString::fromUtf8(t.status.error));
        return false;
    }
    return true;
}

// --- The descriptions the engine has let go of ---
void VulkanWindow::tracedReleaseHeld() {
    TracedState& t = *m_traced;
    const auto   release = [&](std::deque<HeldScene>& held, std::uint64_t alsoBelow) {
        // The newest description of this kind the engine has taken in is the one it reads; every
        // older one — and, for the lighting ones, every one older than the scene now in — is free.
        std::uint64_t current = alsoBelow;
        for (const HeldScene& h : held) {
            if (h.version <= t.status.sceneVersion) {
                current = std::max(current, h.version);
            }
        }
        while (!held.empty() && held.front().version < current) {
            held.pop_front();
        }
    };
    release(t.scenes, 0);
    std::uint64_t sceneIn = 0;
    for (const HeldScene& h : t.scenes) {
        if (h.version <= t.status.sceneVersion) {
            sceneIn = std::max(sceneIn, h.version);
        }
    }
    release(t.lightings, sceneIn);
}

// --- The scene changed: the PBR shading shows until the new picture is in ---
void VulkanWindow::tracedSendScene(const TracedNow& now, bool busy) {
    TracedState&       t = *m_traced;
    renderapi::Engine* engine = t.engine->get();
    tracedShow(false);
    if (busy) {
        t.scenePending = false;
        tracedAnnounce(tr("Rendered: waiting for the pose"));
        return;
    }
    if (!t.scenePending || !(now.scene == t.pendingScene)) {
        t.pendingScene = now.scene;
        t.scenePending = true;
        t.sceneChangedAt.restart();
    }
    if (t.sceneChangedAt.elapsed() < kSceneSettleMs) {
        return; // (the poll timer comes back)
    }
    if (t.status.sceneVersion < t.sceneVersion) {
        // The engine is still taking the LAST scene in (seconds, on a heavy or displaced
        // one): a scene captured now — every posed vertex, every composite — would only
        // replace one it has not read, and be held here until a later one is. It is sent
        // once that one is in; the rasterized shading shows meanwhile either way.
        tracedAnnounce(tr("Rendered: updating…"));
        return; // (the poll timer comes back)
    }
    std::shared_ptr<RenderSceneHolder> captured = captureRenderSceneWith(t.composites);
    if (!captured) {
        return;
    }
    const std::uint64_t version =
        engine->update(captured->scene(), tracedSettings(t.deviceId, now.pixels, now.exposure, now.scene.overBackdrop), renderapi::kUpdateScene);
    if (version == 0) {
        stopTraced(tr("The render engine stopped."));
        return;
    }
    ++t.updatesSent;
    ++t.scenesSent;
    t.sceneVersion = version;
    t.sceneUpdate = t.updatesSent;
    t.scenes.push_back({version, std::move(captured)});
    t.sentScene = now.scene;
    t.sentLighting = now.lighting;
    t.sentCamera = now.camera;
    t.scenePending = false;
    t.mark("a scene update");
    tracedAnnounce(tr("Rendered: updating…"));
}

// --- The lighting or the camera changed: sent once the last update's picture has been shown ---
void VulkanWindow::tracedSendLightingOrCamera(const TracedNow& now) {
    TracedState&       t = *m_traced;
    renderapi::Engine* engine = t.engine->get();
    const bool         caughtUp = t.status.updatesShown >= t.updatesSent;
    if (caughtUp && !(now.lighting == t.sentLighting)) {
        if (std::shared_ptr<RenderSceneHolder> captured = captureRenderLightingOnly()) {
            const std::uint64_t version =
                engine->update(captured->scene(), tracedSettings(t.deviceId, now.pixels, now.exposure, now.scene.overBackdrop), renderapi::kUpdateLighting);
            if (version != 0) {
                ++t.updatesSent;
                ++t.lightingsSent;
                t.lightings.push_back({version, std::move(captured)});
                t.sentLighting = now.lighting;
                t.mark("a lighting update");
            }
        }
    }
    // (In the SAME tick as a lighting update where both changed — a camera that carries its
    // headlamp moves its light with it — so that the picture shown waits for one round, not two.)
    if (caughtUp && !(now.camera == t.sentCamera)) {
        renderapi::Scene cameraOnly;
        cameraOnly.camera = renderCamera(m_renderer->camera());
        if (engine->update(cameraOnly, tracedSettings(t.deviceId, now.pixels, now.exposure, now.scene.overBackdrop), renderapi::kUpdateCamera) != 0) {
            ++t.updatesSent;
            t.sentCamera = now.camera;
            t.mark("a camera update");
        }
    }
}

// --- The picture: shown once it is a picture of the scene as it stands ---
bool VulkanWindow::tracedTakePicture(const TracedNow& now) {
    TracedState&       t = *m_traced;
    renderapi::Engine* engine = t.engine->get();
    const bool sceneShown = t.status.sceneVersion >= t.sceneVersion && t.status.updatesShown >= t.sceneUpdate &&
                            t.status.imageWidth > 0 && t.status.imageHeight > 0;
    // (A picture of ANOTHER SIZE than the viewport — the window is being resized, the engine has
    // not delivered the new size yet — is not even copied out: it would not be shown (below), and
    // a copy of it is tens of megabytes at every step of the resize.)
    const bool viewportSized = t.status.imageWidth == now.pixels.width() && t.status.imageHeight == now.pixels.height();
    if (sceneShown && viewportSized && t.status.imageVersion != t.imageVersion) {
        // (Copied ONCE, from the engine into the buffer the renderer uploads from: a full-size
        // float picture is tens of megabytes, and this runs thirty times a second.)
        float* const buffer = m_renderer->beginTracedImage(static_cast<uint32_t>(t.status.imageWidth),
                                                           static_cast<uint32_t>(t.status.imageHeight));
        if (buffer != nullptr && engine->copyImage(buffer, t.status.imageWidth, t.status.imageHeight)) {
            m_renderer->commitTracedImage();
            t.imageVersion = t.status.imageVersion;
            t.shownWidth = t.status.imageWidth;
            t.shownHeight = t.status.imageHeight;
            requestUpdate();
        }
    }
    // (A picture of ANOTHER SIZE than the viewport — the window is being resized, the engine has
    // not delivered the new size yet — is not shown: drawn over the new viewport it would be the
    // old picture stretched. The rasterized shading stands in until the sizes agree.)
    const bool sized = t.shownWidth == now.pixels.width() && t.shownHeight == now.pixels.height();
    tracedShow(sceneShown && t.imageVersion != 0 && sized);
    return sceneShown;
}

// --- POSESTUDIO_TRACED_TRACE: how long the last description's pictures took ---
void VulkanWindow::tracedReportLatency(bool sceneShown) {
    TracedState& t = *m_traced;
    if (t.traceKind != nullptr) {
        if (!t.traceShown && sceneShown && t.status.updatesShown >= t.traceUpdate && t.status.imageVersion != t.traceImageAtSend) {
            t.traceShown = true;
            std::fprintf(stderr, "[traced] %s: its first picture after %lld ms (sample %d of %d, %dx%d)\n", t.traceKind,
                         static_cast<long long>(t.traceClock.elapsed()), t.status.sample, t.status.samples, t.status.imageWidth,
                         t.status.imageHeight);
            std::fflush(stderr);
        }
        if (t.traceShown && t.status.samples > 0 && t.status.sample >= t.status.samples && t.status.updatesShown >= t.updatesSent) {
            std::fprintf(stderr, "[traced] %s: finished after %lld ms\n", t.traceKind, static_cast<long long>(t.traceClock.elapsed()));
            std::fflush(stderr);
            t.traceKind = nullptr;
        }
    }
}

// --- The line under the viewport strip ---
void VulkanWindow::tracedAnnounceProgress(bool sceneShown) {
    TracedState& t = *m_traced;
    if (!sceneShown) {
        tracedAnnounce(tr("Rendered: updating…"));
    } else if (t.status.samples > 0 && t.status.sample < t.status.samples) {
        tracedAnnounce(tr("Rendered: %1 / %2 samples").arg(t.status.sample).arg(t.status.samples));
    } else {
        tracedAnnounce(tr("Rendered"));
    }
}

bool VulkanWindow::scriptTracedMetric(const QString& name, double& value) const {
    const QString n = name.toLower();
    if (n == QLatin1String("traced.on")) {
        value = m_traced ? 1.0 : 0.0;
    } else if (n == QLatin1String("traced.shown")) {
        value = tracedShown() ? 1.0 : 0.0;
    } else if (n == QLatin1String("traced.sample")) {
        value = m_traced ? m_traced->status.sample : 0.0;
    } else if (n == QLatin1String("traced.samples")) {
        value = m_traced ? m_traced->status.samples : 0.0;
    } else if (n == QLatin1String("traced.done")) {
        // The picture on screen is the finished one: every sample of the scene, the lighting
        // and the camera as they stand.
        value = (m_traced && tracedShown() && m_traced->status.samples > 0 && m_traced->status.sample >= m_traced->status.samples &&
                 m_traced->status.updatesShown >= m_traced->updatesSent && m_traced->imageVersion == m_traced->status.imageVersion)
                    ? 1.0
                    : 0.0;
    } else if (n == QLatin1String("traced.updates")) {
        value = m_traced ? static_cast<double>(m_traced->updatesSent) : 0.0;
    } else if (n == QLatin1String("traced.scenes")) {
        value = m_traced ? static_cast<double>(m_traced->scenesSent) : 0.0;
    } else if (n == QLatin1String("traced.lightings")) {
        value = m_traced ? static_cast<double>(m_traced->lightingsSent) : 0.0;
    } else if (n == QLatin1String("traced.width")) {
        value = m_traced ? m_traced->shownWidth : 0.0;
    } else if (n == QLatin1String("traced.height")) {
        value = m_traced ? m_traced->shownHeight : 0.0;
    } else if (n == QLatin1String("traced.held")) {
        value = m_traced ? static_cast<double>(m_traced->scenes.size() + m_traced->lightings.size()) : 0.0;
    } else {
        return false;
    }
    return true;
}

} // namespace pose
