// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file rendersession.cpp
 * @brief A production render driven from the GUI thread. See rendersession.h.
 */

#include "rendersession.h"

#include "enhanceservice.h"
#include "enhancestage.h"
#include "errorreporter.h" // a render or a pass that failed is reported (diagnostics/)
#include "perflog.h"       // a render's time, for the session's log

#include "parallelfor.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QSignalBlocker>

#include <tinyexr.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>

namespace pose {

namespace {

constexpr int kPollMs = 100;

/// The process's engine library: loaded on first use, kept until the application is about to
/// quit (shutDownEngine below).
struct EngineSlot {
    std::unique_ptr<RenderEngineLibrary> library;
    QString                              error;
    bool                                 tried = false;
};
EngineSlot& engineSlot() {
    static EngineSlot slot;
    return slot;
}

/// Every session alive (the GUI thread's own list): the renders shutDownEngine ends.
QVector<RenderSession*>& liveSessions() {
    static QVector<RenderSession*> sessions;
    return sessions;
}

/// THE ENGINE GOES WHILE THE APPLICATION IS ALIVE (QCoreApplication::aboutToQuit, connected when
/// the library is first loaded): every session's render is ended — each session says so to its
/// listeners, which are still there — and the library's shared engine destroyed. Left to the
/// slot's own destructor it would be destroyed at process exit, among the static destructors:
/// on Windows the engine library's own statics outlive that, but where exit handlers run in
/// reverse order of registration (Linux, macOS) the library — loaded AFTER this slot was made —
/// has its statics torn down first, and Engine::destroy() would run code of a library whose
/// tables are gone. From here on engine() answers "no engine", with the reason.
void shutDownEngine() {
    const QVector<RenderSession*> sessions = liveSessions(); // (a copy: a listener may end a session)
    for (RenderSession* session : sessions) {
        if (liveSessions().contains(session)) {
            session->stop();
        }
    }
    EngineSlot& slot = engineSlot();
    if (slot.library) {
        slot.library.reset();
        slot.error = QCoreApplication::translate("pose::RenderSession", "The application is closing.");
    }
}

/// THE LARGEST PICTURE a session renders: no side over 16384 pixels, and no more than 8192 × 8192
/// pixels' worth whatever the shape. The Render window's sizes end at 8.3 megapixels; only a
/// scripted `render <name> <w> <h>` asks for more — and past this bound the float picture alone
/// is gigabytes, the 8-bit picture more than a QImage is sure to allocate, and an OpenEXR file's
/// byte count more than its encoder's `int` holds. A size over the area is brought down in
/// proportion (to even numbers), so the picture keeps its shape.
constexpr int    kMaxRenderSide = 16384;
constexpr double kMaxRenderPixels = 8192.0 * 8192.0;

/// The count of running final renders, announced (RenderSession::activity).
int g_activeRenders = 0;

/// The session whose render the process's SHARED engine is running now (null: it is free). An
/// engine instance renders one thing at a time and its start() ends what it was rendering, so
/// a second session must not start on it meanwhile (RenderSession::start).
const RenderSession* g_sharedEngineUser = nullptr;

} // namespace

QString RenderDevice::label() const {
    switch (type) {
    case renderapi::DeviceType::Cuda: return name + QStringLiteral(" (CUDA)");
    case renderapi::DeviceType::Optix: return name + QStringLiteral(" (OptiX)");
    case renderapi::DeviceType::Hip: return name + QStringLiteral(" (HIP)");
    case renderapi::DeviceType::OneApi: return name + QStringLiteral(" (oneAPI)");
    case renderapi::DeviceType::Metal: return name + QStringLiteral(" (Metal)");
    default: return name;
    }
}

RenderSession::RenderSession(QObject* parent) : QObject(parent) {
    m_timer.setInterval(kPollMs);
    connect(&m_timer, &QTimer::timeout, this, &RenderSession::poll);
    liveSessions().push_back(this);
}

RenderSession::~RenderSession() {
    liveSessions().removeOne(this);
    if (m_stageCounted) {
        // (Its run ends with the stage, below: the count is given back now — and ANNOUNCED, as
        // finishRun announces the render's own: the notifier is the process's, not this session's,
        // and the viewport's Rendered mode, paused for the pass, would otherwise stay paused until
        // some later render ended.)
        m_stageCounted = false;
        g_activeRenders = std::max(g_activeRenders - 1, 0);
        emit activity()->changed(g_activeRenders);
    }
    // A render still running is ended WITHOUT a word to the session's listeners: they are its
    // owner's slots, and an owner that holds the session by value is half destroyed by now (its
    // later members are gone, its QObject base and so the connections are not). Nobody is left
    // to show a last image either.
    const QSignalBlocker quiet(this);
    if (m_running) {
        m_engine->cancel(); // (returns once the engine no longer reads the scene)
        finishRun();
    }
}

bool RenderSession::engineInstalled() {
    return RenderEngineLibrary::present(RenderEngineLibrary::cyclesDirectory());
}

renderapi::Engine* RenderSession::engine(QString* error) {
    EngineSlot& slot = engineSlot();
    if (!slot.tried) {
        slot.tried = true;
        slot.library = RenderEngineLibrary::load(RenderEngineLibrary::cyclesDirectory(), &slot.error);
        if (slot.library && QCoreApplication::instance() != nullptr) {
            QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, QCoreApplication::instance(),
                             [] { shutDownEngine(); });
        }
    }
    if (!slot.library && error != nullptr) {
        *error = slot.error;
    }
    return slot.library ? slot.library->engine() : nullptr;
}

std::unique_ptr<RenderEngineInstance> RenderSession::createEngine(QString* error) {
    if (engine(error) == nullptr) {
        return nullptr;
    }
    return engineSlot().library->createEngine();
}

int RenderSession::activeRenders() {
    return g_activeRenders;
}

RenderActivity* RenderSession::activity() {
    static RenderActivity notifier;
    return &notifier;
}

QString RenderSession::engineName() {
    renderapi::Engine* e = engine();
    return e != nullptr ? QStringLiteral("%1 %2").arg(QString::fromUtf8(e->name()), QString::fromUtf8(e->version())) : QString();
}

QVector<RenderDevice> RenderSession::devices() {
    QVector<RenderDevice> out;
    renderapi::Engine*    e = engine();
    if (e == nullptr) {
        return out;
    }
    const int count = e->deviceCount();
    for (int i = 0; i < count; ++i) {
        renderapi::DeviceInfo info;
        if (e->device(i, info)) {
            out.push_back({QString::fromUtf8(info.id), QString::fromUtf8(info.name), info.type});
        }
    }
    return out;
}

void RenderSession::clampSize(int& width, int& height) {
    width = std::clamp(width, 16, kMaxRenderSide);
    height = std::clamp(height, 16, kMaxRenderSide);
    const double pixels = static_cast<double>(width) * static_cast<double>(height);
    if (pixels > kMaxRenderPixels) {
        const double scale = std::sqrt(kMaxRenderPixels / pixels);
        width = std::max(16, static_cast<int>(width * scale) & ~1);
        height = std::max(16, static_cast<int>(height * scale) & ~1);
    }
}

QString RenderSession::defaultDeviceId() {
    const QVector<RenderDevice> all = devices();
    // A hardware ray-tracing device first (OptiX, Metal), then any other GPU, then the CPU.
    for (const renderapi::DeviceType wanted :
         {renderapi::DeviceType::Optix, renderapi::DeviceType::Metal, renderapi::DeviceType::Cuda, renderapi::DeviceType::Hip,
          renderapi::DeviceType::OneApi}) {
        for (const RenderDevice& device : all) {
            if (device.type == wanted) {
                return device.id;
            }
        }
    }
    return QString();
}

bool RenderSession::start(std::shared_ptr<RenderSceneHolder> scene, const RenderOptions& options, QString* error) {
    stop(); // (this session's own render, if one is running)
    renderapi::Engine* e = engine(error);
    if (e == nullptr) {
        return false;
    }
    if (!scene) {
        if (error != nullptr) {
            *error = tr("There is no scene to render.");
        }
        return false;
    }
    // WHICH ENGINE. The shared one while it is free. While ANOTHER session's render is on it — the
    // Render window's, when a material is saved and its icon rendered meanwhile — an instance of
    // this session's own: starting on the shared engine would end that render without a word to
    // its session, which would go on reading this render's status and pixels as its own. A second
    // instance costs what a render costs anyway (every final render builds its own session inside
    // the engine); the two share the device for as long as both run.
    const bool sharedEngineBusy = g_sharedEngineUser != nullptr && g_sharedEngineUser != this;
    if (sharedEngineBusy) {
        if (!m_ownEngine) {
            m_ownEngine = createEngine();
        }
        if (!m_ownEngine) {
            if (error != nullptr) {
                *error = tr("The render engine is busy with another render and could not start a second one beside it.");
            }
            return false;
        }
        e = m_ownEngine->get();
    }
    const RenderSceneHolder::View view = scene->view();
    m_scene = std::move(scene);
    m_options = options;
    m_cartoon = false; // (an engine's render from here on)
    m_cartoonSupersample = 1;
    m_cartoonSupersampleAsked = 1;
    clampSize(m_options.width, m_options.height); // (options() says the size rendered)
    m_options.samples = std::clamp(options.samples, 1, 1 << 20);
    m_tonemap = view.tonemap;
    m_look = view.look;
    m_post = view.post;
    std::vector<float>().swap(m_base);
    m_bloomSource = BloomSource();
    m_coverageBase = QImage();
    m_unprocessed = QImage();
    m_unprocessedMade = false;
    m_unprocessedIsImage = false;
    m_deviceId = options.deviceId.toUtf8();

    renderapi::Settings settings;
    settings.width = m_options.width;
    settings.height = m_options.height;
    settings.samples = m_options.samples;
    settings.device = m_deviceId.isEmpty() ? nullptr : m_deviceId.constData();
    settings.denoise = m_options.denoise ? 1 : 0;
    settings.exposure = view.exposure;
    settings.transparentBackground = m_options.transparent ? 1 : 0;

    // GAUSSIAN SPLATS: the engine cannot draw them, so the scene is rendered over nothing — its
    // floor's shadows kept as coverage — and composited into the capture's own layers, which the
    // viewport draws now at this render's size (splatcomposite.h). An IMAGE BACKDROP the same
    // way: the picture is the layers' backdrop (and a transparent render asks for none).
    m_composite.reset();
    m_composited = false;
    m_coverage = QImage();
    // WHAT A START THAT FAILS LEAVES BEHIND: nothing of this render — no scene held, no composite
    // (two float pictures of the render's size), no linear buffer — and a status that says so.
    const auto failStart = [&](const QString& why) {
        m_scene.reset();
        m_composite.reset();
        m_composited = false;
        std::vector<float>().swap(m_linear);
        m_status = renderapi::Status{};
        m_status.state = renderapi::State::Failed;
        qstrncpy(m_status.error, why.toUtf8().constData(), sizeof(m_status.error));
        if (error != nullptr) {
            *error = why;
        }
        ErrorReporter::report(ErrorReporter::Kind::Failure, QStringLiteral("render.cycles.start"), why,
                              QStringLiteral("%1 x %2, %3 samples").arg(m_options.width).arg(m_options.height).arg(m_options.samples));
        emit statusChanged();
        return false;
    };
    // (The composite's layers and the linear picture are the render's size in floats — a gigabyte
    // at the largest: where there is no room for them the render does not start, and says why.)
    try {
        if (std::shared_ptr<RenderSplatLayers> layers = m_scene->splatLayers(m_options.width, m_options.height, !m_options.transparent)) {
            if (layers->width == m_options.width && layers->height == m_options.height) {
                SplatComposite::View compositeView;
                compositeView.tonemap = m_tonemap;
                compositeView.exposure = view.exposure;
                compositeView.transparent = m_options.transparent;
                const renderapi::Environment& environment = m_scene->scene().environment;
                for (int c = 0; c < 3; ++c) {
                    compositeView.backdropColor[c] = environment.backdropColor[c];
                }
                m_composite = std::make_unique<SplatComposite>(std::move(*layers), compositeView);
                m_composited = true;
                settings.transparentBackground = 1;
                settings.shadowAlpha = 1;
            }
        }
        m_linear.assign(static_cast<std::size_t>(m_options.width) * static_cast<std::size_t>(m_options.height) * 4u, 0.0f);
    } catch (const std::bad_alloc&) {
        m_image = QImage();
        m_comparison = QImage();
        emit imageChanged();
        return failStart(tr("There is not enough memory for a picture of %1 × %2 pixels.").arg(m_options.width).arg(m_options.height));
    }

    // THE CARD: the AI Enhance pass's helper holds gigabytes of it. A pass in flight is ended and
    // the helper told to quit — unless its idle model may stay, where it takes little of the card
    // (enhanceservice.h's makeRoomForRender) — whichever session's render this is. This session's
    // own pass lets its result go.
    if (m_stage) {
        m_stage->clear();
    }
    if (EnhanceService* service = EnhanceService::existing()) {
        service->makeRoomForRender(tr("A render started."));
    }
    m_image = QImage();
    m_comparison = QImage();
    m_shownVersion = 0;
    // (Said: the stop() above showed the render it ended one last time, and a listener that shows
    // image() — the Render window — would keep that picture up, under the new render's status,
    // until this one's first pixels arrive. It shows "no picture yet" instead.)
    emit imageChanged();
    if (!e->start(m_scene->scene(), settings)) {
        renderapi::Status refused;
        e->status(refused);
        return failStart(QString::fromUtf8(refused.error));
    }
    m_engine = e;
    if (!sharedEngineBusy) {
        g_sharedEngineUser = this;
    }
    m_running = true;
    ++g_activeRenders;
    emit activity()->changed(g_activeRenders);
    e->status(m_status);
    m_timer.start();
    emit statusChanged();
    return true;
}

bool RenderSession::showPicture(CartoonPicture picture) {
    stop();
    if (picture.width <= 0 || picture.height <= 0 ||
        picture.linear.size() < static_cast<std::size_t>(picture.width) * static_cast<std::size_t>(picture.height) * 4u) {
        return false;
    }
    QImage image(picture.width, picture.height, QImage::Format_RGBA8888);
    if (image.isNull()) {
        return false; // (no memory for the 8-bit picture — before anything the session held is touched)
    }
    m_composite.reset();
    m_composited = false;
    m_coverage = QImage();
    m_coverageBase = QImage();
    std::vector<float>().swap(m_base); // (a Cartoon picture has its look drawn in: nothing to relook)
    m_bloomSource = BloomSource();
    if (m_stage) {
        m_stage->clear(); // (the pass is for an engine's render: Render AI renders one first)
    }
    m_cartoon = true;
    m_cartoonSupersample = std::max(picture.supersample, 1);
    m_cartoonSupersampleAsked = std::max(picture.supersampleAsked, m_cartoonSupersample);
    m_options.width = picture.width;
    m_options.height = picture.height;
    m_options.transparent = picture.transparent;
    m_linear = std::move(picture.linear);
    m_image = std::move(image);
    // (Premultiplied by its coverage, as an engine's transparent render. No tonemap: the cartoon
    // renderer's colors are the colors shown. Light where nothing covers — the Glow round a
    // figure — is given coverage: displayPictureOf.)
    displayPictureOf(m_linear.data(), m_options.width, m_options.height, m_image, /*tonemap=*/false,
                     /*keepAlpha=*/picture.transparent, /*lightAsCoverage=*/picture.transparent);
    // THE COMPARISON (Compare): the PBR Shaded mode's picture of the same view, made into the
    // 8-bit picture the window shows while Compare is held — through the sRGB curve, or the ACES
    // fit first where it is linear light (a transparent one: renderscene.h). None if it is not
    // a picture of the same size.
    m_comparison = QImage();
    const std::size_t pixels = static_cast<std::size_t>(picture.width) * static_cast<std::size_t>(picture.height);
    if (picture.comparison.size() >= pixels * 4u) {
        QImage comparison(picture.width, picture.height, QImage::Format_RGBA8888);
        if (!comparison.isNull()) {
            displayPictureOf(picture.comparison.data(), picture.width, picture.height, comparison,
                             picture.comparisonTonemap, picture.transparent, /*lightAsCoverage=*/picture.transparent);
            m_comparison = std::move(comparison);
        }
    }
    // THE PICTURE BEFORE ITS POST PROCESSING (the Post Processing tab's Compare): drawn beside it
    // where the scene has post processing; where it has none the picture is its own.
    m_unprocessed = QImage();
    m_unprocessedMade = true;
    m_unprocessedIsImage = !picture.postApplied;
    if (picture.postApplied && picture.unprocessed.size() >= pixels * 4u) {
        QImage unprocessed(picture.width, picture.height, QImage::Format_RGBA8888);
        if (!unprocessed.isNull()) {
            displayPictureOf(picture.unprocessed.data(), picture.width, picture.height, unprocessed, /*tonemap=*/false,
                             /*keepAlpha=*/picture.transparent, /*lightAsCoverage=*/picture.transparent);
            m_unprocessed = std::move(unprocessed);
        }
    }
    m_status = renderapi::Status{};
    m_status.state = renderapi::State::Finished;
    m_status.progress = 1.0f;
    m_status.seconds = picture.seconds;
    emit imageChanged();
    emit statusChanged();
    emit ended();
    return true;
}

void RenderSession::stop() {
    if (!m_running) {
        return;
    }
    m_engine->cancel(); // (returns once the engine no longer reads the scene)
    m_engine->status(m_status);
    if (m_status.imageVersion != m_shownVersion || m_image.isNull()) {
        refreshImage(); // (the last pixels, if any came since the picture shown was made)
    }
    finishRun();
}

void RenderSession::clear() {
    stop();
    if (m_stage) {
        m_stage->clear(); // (a pass in flight is ended; the pass's results go with the picture)
    }
    m_composite.reset();
    m_composited = false;
    m_coverage = QImage();
    m_coverageBase = QImage();
    std::vector<float>().swap(m_base);
    m_bloomSource = BloomSource();
    std::vector<float>().swap(m_linear);
    m_image = QImage();
    m_comparison = QImage();
    m_unprocessed = QImage();
    m_unprocessedMade = false;
    m_unprocessedIsImage = false;
    m_parts.clear();
    m_cartoon = false;
    m_cartoonSupersample = 1;
    m_cartoonSupersampleAsked = 1;
    m_shownVersion = 0;
    m_status = renderapi::Status{};
    emit imageChanged();
    emit statusChanged();
}

bool RenderSession::waitUntilEnded(int timeoutMs) {
    if (m_running) {
        QEventLoop loop;
        QTimer     giveUp;
        giveUp.setSingleShot(true);
        connect(this, &RenderSession::ended, &loop, &QEventLoop::quit);
        connect(&giveUp, &QTimer::timeout, this, &RenderSession::stop);
        connect(&giveUp, &QTimer::timeout, &loop, &QEventLoop::quit);
        if (timeoutMs > 0) {
            giveUp.start(timeoutMs);
        }
        loop.exec();
    }
    return m_status.state == renderapi::State::Finished && hasImage();
}

void RenderSession::finishRun() {
    m_timer.stop();
    m_running = false;
    if (m_status.state == renderapi::State::Finished) {
        PerfLog::record("render.cycles", static_cast<double>(m_status.seconds) * 1000.0);
    }
    if (m_status.state == renderapi::State::Failed) {
        // What the engine said of it (a device out of memory, a kernel that would not load): the
        // developers', with the size it was asked for.
        ErrorReporter::report(ErrorReporter::Kind::Failure, QStringLiteral("render.cycles"), QString::fromUtf8(m_status.error),
                              QStringLiteral("%1 x %2, %3 samples, after %4 s")
                                  .arg(m_options.width)
                                  .arg(m_options.height)
                                  .arg(m_options.samples)
                                  .arg(static_cast<int>(m_status.seconds)));
    }
    m_engine = nullptr; // (the engine's next render is not this session's to read)
    if (g_sharedEngineUser == this) {
        g_sharedEngineUser = nullptr;
    }
    g_activeRenders = std::max(g_activeRenders - 1, 0);
    emit activity()->changed(g_activeRenders);
    // THE HANDS AND FEET the picture shows (renderparts.h): AI Enhance's close-ups are laid in by
    // them — read from the scene as it was captured, while it is still held, and only where the
    // pass can run.
    m_parts.clear();
    // (They are of the scene as the UNBENT camera sees it — partsForStage() withholds them under
    // a lens that bends the picture, a distortion or a fisheye: they would lie beside the hands
    // they are for, and such a picture is enhanced without close-ups. Read whatever the look is
    // now: the post processing may be changed after the render, relook().)
    if (m_scene && m_status.state == renderapi::State::Finished && !m_image.isNull() && EnhanceService::helperPresent()) {
        m_parts = m_scene->renderParts(m_image.width(), m_image.height());
    }
    m_scene.reset(); // the engine is done with it
    // (… and so is the composite: the last image has been made — stop() and poll() refresh it
    // before they come here — and its plate and front layers are two float pictures of the
    // render's size, 266 MB at 4K, that nothing reads again. compositesSplats() remembers.)
    m_composite.reset();
    // A finished render's picture is the AI Enhance pass's to run on, when it is asked to — handed
    // over BEFORE the end is announced, so that a listener of ended() can run the pass on it (the
    // Render window's Render AI, which renders first when no Cycles render is shown). (Not from
    // the destructor: its signals are blocked, and its stage goes with it.)
    const bool finished = m_status.state == renderapi::State::Finished && !m_image.isNull();
    if (finished && m_stage && !signalsBlocked()) {
        m_stage->setPicture(m_image, m_coverage, partsForStage());
    }
    emit statusChanged();
    emit ended();
}

std::vector<RenderPart> RenderSession::partsForStage() const {
    return m_look.warps() ? std::vector<RenderPart>() : m_parts;
}

bool RenderSession::canRelook() const {
    const std::size_t pixels = static_cast<std::size_t>(std::max(m_options.width, 0)) * static_cast<std::size_t>(std::max(m_options.height, 0));
    return !m_running && !m_cartoon && !m_image.isNull() && pixels > 0 && m_base.size() == pixels * 4u && m_linear.size() == pixels * 4u &&
           (m_status.state == renderapi::State::Finished || m_status.state == renderapi::State::Cancelled);
}

bool RenderSession::relook(const PostSettings& post) {
    if (!canRelook()) {
        return false;
    }
    const PostSettings wanted = clampedPostSettings(post);
    const CameraLook   look = lookWithPost(m_look, wanted);
    m_post = wanted;
    if (look == m_look) {
        return true; // (the picture is that already)
    }
    // (The picture shown may be held by a listener — the Render window's view shows a shallow
    // copy: a fresh one is written, as refreshImage writes one.)
    QImage image(m_options.width, m_options.height, QImage::Format_RGBA8888);
    if (image.isNull()) {
        return false;
    }
    m_image = std::move(image);
    m_look = look;
    std::copy(m_base.begin(), m_base.end(), m_linear.begin());
    applyLook(/*displayMade=*/false);
    // The AI Enhance pass's results were made of the picture as it was: it is handed the new one
    // (which lets them go), as a render that finishes hands it one.
    if (m_stage && m_status.state == renderapi::State::Finished) {
        m_stage->setPicture(m_image, m_coverage, partsForStage());
    }
    emit imageChanged();
    emit statusChanged();
    return true;
}

const QImage& RenderSession::image() const {
    return (m_stage && m_stage->showsEnhanced()) ? m_stage->shown() : m_image;
}

bool RenderSession::hasUnprocessed() const {
    if (m_running || m_image.isNull()) {
        return false;
    }
    if (m_cartoon) {
        return m_unprocessedIsImage || !m_unprocessed.isNull();
    }
    return canRelook();
}

const QImage& RenderSession::unprocessedImage() const {
    if (m_cartoon) {
        return m_unprocessedIsImage ? m_image : m_unprocessed;
    }
    // AN ENGINE'S PICTURE before its post processing is made of the picture kept from before its
    // look (m_base), the first time it is asked for: the look with every post setting off — the
    // camera's white balance and a fisheye's bend are the camera's, and stay — applied as
    // applyLook applies one, onto a copy.
    if (!m_unprocessedMade && canRelook()) {
        m_unprocessedMade = true;
        m_unprocessed = QImage();
        const int w = m_options.width;
        const int h = m_options.height;
        try {
            std::vector<float> linear(m_base);
            const CameraLook   look = lookWithPost(m_look, postSettingsOff());
            PictureBloom       bloom = bloomOfSource(m_bloomSource, look);
            bloom.asCoverage = m_options.transparent;
            if (look.any() || !bloom.empty()) {
                applyCameraLook(linear.data(), w, h, look, /*bendFisheye=*/true, &bloom, /*tonemapped=*/m_tonemap);
            }
            QImage image(w, h, QImage::Format_RGBA8888);
            if (!image.isNull()) {
                displayPictureOf(linear.data(), w, h, image, m_tonemap, m_options.transparent);
                m_unprocessed = std::move(image);
            }
        } catch (const std::bad_alloc&) {
            m_unprocessed = QImage(); // (no room: Compare has nothing to show)
        }
    }
    return m_unprocessed;
}

EnhanceStage* RenderSession::enhanceStage() {
    if (!m_stage) {
        m_stage = std::make_unique<EnhanceStage>();
        connect(m_stage.get(), &EnhanceStage::shownChanged, this, &RenderSession::imageChanged);
        connect(m_stage.get(), &EnhanceStage::stateChanged, this, &RenderSession::statusChanged);
        connect(m_stage.get(), &EnhanceStage::stateChanged, this, [this]() {
            // An AI Enhance pass that FAILED (never one stopped or interrupted) is reported: its
            // message's first line is the fault, the rest the helper's last log lines.
            if (m_stage->state() == EnhanceStage::State::Failed) {
                const QString message = m_stage->message();
                ErrorReporter::report(ErrorReporter::Kind::Failure, QStringLiteral("render.enhance"),
                                      message.section(QLatin1Char('\n'), 0, 0), message);
            }
        });
        connect(m_stage.get(), &EnhanceStage::runningChanged, this, [this](bool running) {
            if (running == m_stageCounted) {
                return;
            }
            m_stageCounted = running;
            g_activeRenders = running ? g_activeRenders + 1 : std::max(g_activeRenders - 1, 0);
            emit activity()->changed(g_activeRenders);
        });
        if (!m_cartoon && !m_running && m_status.state == renderapi::State::Finished && !m_image.isNull()) {
            m_stage->setPicture(m_image, m_coverage, partsForStage()); // (a render that finished before the pass was asked for)
        }
    }
    return m_stage.get();
}

void RenderSession::poll() {
    renderapi::Engine* e = m_engine;
    if (e == nullptr || !m_running) {
        return;
    }
    const renderapi::Status before = m_status;
    e->status(m_status);
    if (m_status.imageVersion != m_shownVersion) {
        refreshImage();
    }
    const bool ended = m_status.state == renderapi::State::Finished || m_status.state == renderapi::State::Cancelled ||
                       m_status.state == renderapi::State::Failed;
    // (Ten polls a second, and a listener rebuilds its status line at each word: said only when
    // what a listener shows has changed — the state, the sample, the text, the progress by a
    // thousandth, the time by a whole second. An ended render is said by finishRun.)
    const bool changed = m_status.state != before.state || m_status.sample != before.sample || m_status.samples != before.samples ||
                         static_cast<int>(m_status.progress * 1000.0f) != static_cast<int>(before.progress * 1000.0f) ||
                         static_cast<int>(m_status.seconds) != static_cast<int>(before.seconds) ||
                         std::strcmp(m_status.text, before.text) != 0 || std::strcmp(m_status.error, before.error) != 0;
    if (changed && !ended) {
        emit statusChanged();
    }
    // (A listener may have stopped the render, or started another, in that slot.)
    if (ended && m_running && m_engine == e) {
        finishRun();
    }
}

void RenderSession::refreshImage() {
    renderapi::Engine* e = m_engine;
    if (e == nullptr || m_linear.empty()) {
        return;
    }
    const int w = m_options.width;
    const int h = m_options.height;
    if (!e->copyImage(m_linear.data(), w, h)) {
        return;
    }
    m_shownVersion = m_status.imageVersion;
    m_unprocessed = QImage(); // (made again of the new picture when it is asked for: unprocessedImage)
    m_unprocessedMade = false;
    // A picture of the right size is written over in place — unless a listener still holds it
    // (the Render window's view shows a shallow copy of image()): writing through bits() would
    // then first COPY the whole picture, 33 MB at 4K, only to overwrite the copy, at every update
    // of the render. A fresh one costs an allocation; the listener lets the old one go as it
    // takes this one. (Every pixel is written below, by the composite or by makeDisplayPicture.)
    if (m_image.width() != w || m_image.height() != h || !m_image.isDetached()) {
        m_image = QImage(w, h, QImage::Format_RGBA8888);
    }
    if (m_image.isNull()) {
        return; // (no memory for the 8-bit picture: the render goes on unshown; save() says there is none)
    }
    // THE BLOOM (the post processing's: scene/cameralook.h) is the light of the SCENE's bright
    // parts spread about them — made of the engine's own picture, before a capture or a picture
    // backdrop is laid under it (a photograph's white wall does not bloom: the viewport's does
    // not either), and added with the rest of the look (applyLook). What it is made of is kept
    // small (the picture at the bloom's size), so that a bloom of other settings can be made of
    // the finished picture (relook).
    m_bloomSource = makeBloomSource(m_linear.data(), w, h);
    if (m_composite) {
        // Over an image backdrop the engine's coverage is the AI Enhance pass's matte (the
        // backdrop kept: enhancestage.h) — read before the composite writes over the pixels.
        if (m_composite->overPicture()) {
            // (Unshared before it is written: m_coverage is a shallow copy of it.)
            m_coverage = QImage();
            if (m_coverageBase.size() != QSize(w, h)) {
                m_coverageBase = QImage(w, h, QImage::Format_Grayscale8);
            }
            if (!m_coverageBase.isNull()) {
                const float*    linear = m_linear.data();
                uchar*          bits = m_coverageBase.bits();
                const qsizetype stride = m_coverageBase.bytesPerLine();
                parallelFor(h, [&](int y) {
                    const float* in = linear + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u;
                    uchar*       out = bits + static_cast<qsizetype>(y) * stride;
                    for (int x = 0; x < w; ++x) {
                        out[x] = displayToByte(in[4 * x + 3]);
                    }
                });
            }
        }
        // The scene laid into its Gaussian splats or over an image backdrop: the display picture,
        // and the same picture in linear light in place of the engine's (what an OpenEXR file is
        // saved from).
        m_composite->compose(m_linear.data(), m_image.bits(), static_cast<std::size_t>(m_image.bytesPerLine()), m_linear.data());
    }
    // THE PICTURE BEFORE ITS LOOK is kept (the engine's, with its capture or backdrop laid in):
    // a finished render is given other post processing from it without rendering again
    // (relook). Where there is no room for the copy the render goes on without one.
    try {
        m_base.assign(m_linear.begin(), m_linear.end());
    } catch (const std::bad_alloc&) {
        std::vector<float>().swap(m_base);
    }
    // THE PICTURE'S LOOK (scene/cameralook.h): the camera's white balance and the post
    // processing — lens effects, bloom, film grain — on the linear picture, before the tone map:
    // what the viewport's composite does to its own, so a render comes out as the viewport
    // showed it. It goes on the WHOLE picture — the scene with its capture or its backdrop, as
    // the viewport's composite bends and tints them together. (m_linear is the engine's picture
    // copied afresh at every refresh: nothing is applied twice.)
    applyLook(/*displayMade=*/m_composite != nullptr);
    emit imageChanged();
}

void RenderSession::applyLook(bool displayMade) {
    const int w = m_options.width;
    const int h = m_options.height;
    // In a transparent picture the bloom's glow counts as coverage, or it would be lost where
    // nothing else covers.
    PictureBloom bloom = bloomOfSource(m_bloomSource, m_look);
    bloom.asCoverage = m_options.transparent;
    // The coverage the AI Enhance pass keeps a backdrop by is bent with the picture.
    m_coverage = m_coverageBase;
    if (m_look.warps() && !m_coverage.isNull()) {
        bendCoverage();
    }
    if (displayMade && !m_look.any() && bloom.empty()) {
        return; // (the composite's own display picture stands)
    }
    // (The grade and the LUT are of the picture as it is SHOWN: through the tone map where the
    // display picture is made through it.)
    applyCameraLook(m_linear.data(), w, h, m_look, /*bendFisheye=*/true, &bloom, /*tonemapped=*/m_tonemap);
    makeDisplayPicture(m_tonemap, m_options.transparent);
}

void RenderSession::bendCoverage() {
    // The lens's bend alone, on the coverage as a picture of its own (applyCameraLook bends four
    // floats a pixel: the coverage rides in all four).
    const int w = m_coverage.width();
    const int h = m_coverage.height();
    std::vector<float> plane;
    try {
        plane.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    } catch (const std::bad_alloc&) {
        m_coverage = QImage(); // (no room: the pass then enhances the backdrop with the rest)
        return;
    }
    uchar*          bits = m_coverage.bits();
    const qsizetype stride = m_coverage.bytesPerLine();
    parallelFor(h, [&](int y) {
        const uchar* in = bits + static_cast<qsizetype>(y) * stride;
        float*       out = plane.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u;
        for (int x = 0; x < w; ++x) {
            const float c = static_cast<float>(in[x]) / 255.0f;
            out[4 * x + 0] = out[4 * x + 1] = out[4 * x + 2] = out[4 * x + 3] = c;
        }
    });
    CameraLook bend;
    bend.distortion = m_look.distortion;
    bend.fisheyeShare = m_look.fisheyeShare;
    bend.fisheyeSourceTan = m_look.fisheyeSourceTan;
    applyCameraLook(plane.data(), w, h, bend);
    parallelFor(h, [&](int y) {
        const float* in = plane.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u;
        uchar*       out = bits + static_cast<qsizetype>(y) * stride;
        for (int x = 0; x < w; ++x) {
            out[x] = static_cast<uchar>(std::lround(std::clamp(in[4 * x + 3], 0.0f, 1.0f) * 255.0f));
        }
    });
}

void RenderSession::makeDisplayPicture(bool tonemap, bool keepAlpha) {
    displayPictureOf(m_linear.data(), m_options.width, m_options.height, m_image, tonemap, keepAlpha);
}

void RenderSession::displayPictureOf(const float* linear, int w, int h, QImage& into, bool tonemap, bool keepAlpha,
                                     bool lightAsCoverage) {
    // The viewport's last step, per channel, as 8 bits: splatcomposite.h's displayEncode — ONE
    // definition of it, so a render with a capture composited in and one without agree to the level.
    uchar*          bits = into.bits();
    const qsizetype stride = into.bytesPerLine();
    parallelFor(h, [&](int y) {
        const float* in = linear + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u;
        uchar*       out = bits + static_cast<qsizetype>(y) * stride;
        for (int x = 0; x < w; ++x, in += 4, out += 4) {
            // (A transparent picture's color is premultiplied by its coverage: unpremultiply for
            // the 8-bit picture, whose formats store straight alpha.)
            float alpha = keepAlpha ? std::clamp(in[3], 0.0f, 1.0f) : 1.0f;
            // LIGHT WHERE NOTHING COVERS — a Cartoon render's Glow spreads past the figure's
            // outline, as light ADDED to whatever is behind: color with a coverage of nothing.
            // The linear picture holds it so (an OpenEXR file keeps it), but a straight-alpha
            // pixel of no coverage shows nothing, and the 8-bit picture lost the glow at the
            // silhouette. The pixel is given the least coverage that holds its light — its
            // brightest channel — so that over a dark page it is the glow exactly, and over any
            // other a veil of the glow's color.
            if (keepAlpha && lightAsCoverage) {
                alpha = std::max(alpha, std::clamp(std::max(in[0], std::max(in[1], in[2])), 0.0f, 1.0f));
            }
            const float inv = (keepAlpha && alpha > 1.0e-4f) ? 1.0f / alpha : 1.0f;
            out[0] = displayToByte(displayEncode(in[0] * inv, tonemap));
            out[1] = displayToByte(displayEncode(in[1] * inv, tonemap));
            out[2] = displayToByte(displayEncode(in[2] * inv, tonemap));
            out[3] = displayToByte(alpha);
        }
    });
}

bool RenderSession::save(const QString& path, QString* error) const {
    const auto fail = [&](const QString& why) {
        if (error != nullptr) {
            *error = why;
        }
        return false;
    };
    if (m_image.isNull() || m_linear.empty()) {
        return fail(tr("There is no image to save yet."));
    }
    // WHAT IS SHOWN IS SAVED: the AI Enhance pass's picture, when it is the one shown (image()).
    const QImage& shown = image();
    const bool enhanced = (&shown != &m_image);
    if (QFileInfo(path).suffix().compare(QStringLiteral("exr"), Qt::CaseInsensitive) == 0) {
        // The engine's linear pixels, 32-bit float. Encoded in memory and written through QFile,
        // so a path with characters outside the system code page is written like any other. An
        // enhanced picture has no linear pixels of its own: its display values are taken back
        // through the display transform (displayDecode), premultiplied by its alpha as the
        // engine's colors are.
        std::vector<float> decoded;
        const float* pixels = m_linear.data();
        if (enhanced) {
            const QImage rgba = shown.convertToFormat(QImage::Format_RGBA8888);
            decoded.resize(static_cast<std::size_t>(rgba.width()) * static_cast<std::size_t>(rgba.height()) * 4u);
            const bool tonemap = m_tonemap && !m_cartoon;
            // (A level is one of 256: the curve is read off a table, and the rows go across the cores.)
            float levels[256];
            for (int level = 0; level < 256; ++level) {
                levels[level] = displayDecode(static_cast<float>(level) / 255.0f, tonemap);
            }
            const int width = rgba.width();
            parallelFor(rgba.height(), [&](int y) {
                const uchar* in = rgba.constScanLine(y);
                float*       out = decoded.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4u;
                for (int x = 0; x < width; ++x, in += 4, out += 4) {
                    const float alpha = static_cast<float>(in[3]) / 255.0f;
                    for (int c = 0; c < 3; ++c) {
                        out[c] = levels[in[c]] * alpha;
                    }
                    out[3] = alpha;
                }
            });
            pixels = decoded.data();
        }
        unsigned char* buffer = nullptr;
        const char*    exrError = nullptr;
        const int      bytes = SaveEXRToMemory(pixels, shown.width(), shown.height(), 4, /*fp16=*/0, &buffer, &exrError);
        if (bytes <= 0 || buffer == nullptr) {
            const QString why = exrError != nullptr ? QString::fromUtf8(exrError) : tr("The image could not be encoded.");
            if (exrError != nullptr) {
                FreeEXRErrorMessage(exrError);
            }
            return fail(why);
        }
        QFile file(path);
        const bool written = file.open(QIODevice::WriteOnly) && file.write(reinterpret_cast<const char*>(buffer), bytes) == bytes;
        std::free(buffer);
        return written ? true : fail(file.errorString());
    }
    // The 8-bit picture has STRAIGHT alpha. A format with alpha (PNG) keeps it; one without
    // (JPEG) is written by Qt with the alpha dropped — the straight colors as they are, which
    // for a transparent render is the scene's color where it covers and black only where
    // nothing does (an edge pixel is NOT darkened by its coverage).
    const QByteArray format = QFileInfo(path).suffix().toLower().toLatin1();
    if (!QImageWriter::supportedImageFormats().contains(format)) {
        return fail(format.isEmpty() ? tr("The file name has no extension to say what kind of image to write: "
                                          "end it in .png, .jpg or .exr.")
                                     : tr("\"%1\" is not a kind of image that can be written: end the file name in .png, .jpg or .exr.")
                                           .arg(QString::fromLatin1(format)));
    }
    if (!shown.save(path)) {
        return fail(tr("The image could not be written to %1.").arg(path));
    }
    return true;
}

} // namespace pose
