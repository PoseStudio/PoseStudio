// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow.cpp
 * @brief VulkanWindow lifecycle: construction, Vulkan init / teardown / device loss, the scene
 *        state remembered on the renderer's behalf, the import queue, and the event-driven frame.
 *
 * One of the translation units of VulkanWindow — see vulkanwindow.h for the map. This one
 * owns everything that exists BEFORE and AFTER the renderer: the timers are created here, the
 * renderer is built on first expose and released when the platform surface goes away or the
 * device is lost (failDevice is the single device-loss path, so every failure resets the
 * interaction state the same way), and the settings / imports requested while no renderer
 * exists are replayed once it does.
 */

#include "vulkanwindow.h"

#include "figureimportservice.h"
#include "importprogress.h"     // reportImportFailure, importDialogParent: a material preset that could not be applied
#include "materialpresetfile.h" // isMaterialPresetFile: a .duf of an object's surfaces is applied, not imported
#include "importformats.h"
#include "riggedimportservice.h"
#include "splatimportservice.h"
#include "ikdiagnostics.h"
#include "ikscript.h"
#include "modelimportservice.h"
#include "openxrsystem.h" // the headset's device requirements (vr/)
#include "perflog.h"      // the frame's time on this thread, for the session's log
#include "systeminfo.h"   // which graphics card the viewport runs on, for an error report
#include "rendering/vulkancommon.h"
#include "rendering/vulkancontext.h"
#include "rendering/vulkanrenderer.h"
#include "scene/scene.h"
#include "vrsettings.h"

#include <QColor>
#include <QDebug>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QMessageBox>
#include <QSize>
#include <QTimer>
#include <QVulkanInstance>
#include <QtGui/qevent.h> // QPlatformSurfaceEvent lives here (no separate qpa header in binary Qt)

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <utility>
#include <vector>

namespace pose {

namespace {
// The renderer speaks Vulkan extents; the window keeps its app-facing header Vulkan-free by
// reporting a QSize and converting at the one seam.
VkExtent2D toExtent(const QSize& size) {
    return VkExtent2D{static_cast<uint32_t>(size.width()), static_cast<uint32_t>(size.height())};
}

/// POSESTUDIO_GPU_PERF=1: once a second, the desktop frames' GPU time — the whole frame, and the
/// Gaussian splat draw within it (VulkanRenderer::lastGpuTimings) — and, while it is set, every
/// rendered frame asks for the next, so the readout measures continuous rendering as a headset
/// frame is (the headset's own readout is POSESTUDIO_VR_PERF's). A diagnostic lever, like the
/// IK bench: the number a window of eye size gives is what an eye costs.
struct GpuPerf {
    bool          on = qEnvironmentVariableIsSet("POSESTUDIO_GPU_PERF");
    QElapsedTimer clock;
    qint64        windowStart = 0;
    int           frames = 0;
    int           timed = 0;
    double        frameMs = 0.0;
    double        frameMaxMs = 0.0;
    double        splatMs = 0.0;
    double        splatMaxMs = 0.0;
};
GpuPerf g_gpuPerf;

void gpuPerfFrame(const VulkanRenderer& renderer, const QSize& viewport) {
    GpuPerf& p = g_gpuPerf;
    if (!p.clock.isValid()) {
        p.clock.start();
    }
    ++p.frames;
    const VulkanRenderer::GpuTimings& t = renderer.lastGpuTimings();
    if (t.valid) {
        ++p.timed;
        p.frameMs += t.frameMs;
        p.frameMaxMs = std::max(p.frameMaxMs, t.frameMs);
        p.splatMs += t.splatMs;
        p.splatMaxMs = std::max(p.splatMaxMs, t.splatMs);
    }
    const qint64 now = p.clock.nsecsElapsed();
    if (now - p.windowStart < 1'000'000'000) {
        return;
    }
    qInfo().noquote() << QStringLiteral("[gpu perf] %1x%2: %3 frames/s; GPU per frame mean %4 ms, max %5 ms; "
                                        "of it the splats mean %6 ms, max %7 ms")
                             .arg(viewport.width())
                             .arg(viewport.height())
                             .arg(p.frames)
                             .arg(p.timed > 0 ? p.frameMs / p.timed : 0.0, 0, 'f', 2)
                             .arg(p.frameMaxMs, 0, 'f', 2)
                             .arg(p.timed > 0 ? p.splatMs / p.timed : 0.0, 0, 'f', 2)
                             .arg(p.splatMaxMs, 0, 'f', 2);
    p.windowStart = now;
    p.frames = p.timed = 0;
    p.frameMs = p.frameMaxMs = p.splatMs = p.splatMaxMs = 0.0;
}

/// Tells the diagnostics which graphics card the viewport runs on (diagnostics/systeminfo.h): its
/// name, driver and memory are the first thing a rendering fault's report is read for. Plain
/// values — nothing of it identifies the computer.
void publishGraphicsCard(VkInstance instance, const VulkanContext& context) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(context.physicalDevice(), &properties);
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(context.physicalDevice(), &memory);

    SystemInfo::Gpu gpu;
    gpu.name = QString::fromUtf8(properties.deviceName);
    gpu.vendorId = properties.vendorID;
    gpu.deviceId = properties.deviceID;
    gpu.driverVersion = properties.driverVersion;
    gpu.apiVersion = properties.apiVersion;
    gpu.deviceType = static_cast<int>(properties.deviceType);
    gpu.samples = static_cast<int>(context.sampleCount());
    for (uint32_t i = 0; i < memory.memoryHeapCount; ++i) {
        if (memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            gpu.memoryBytes += memory.memoryHeaps[i].size;
        }
    }
    uint32_t count = 0;
    if (vkEnumeratePhysicalDevices(instance, &count, nullptr) == VK_SUCCESS && count > 0) {
        std::vector<VkPhysicalDevice> devices(count);
        if (vkEnumeratePhysicalDevices(instance, &count, devices.data()) >= 0) {
            for (uint32_t i = 0; i < count; ++i) {
                if (devices[i] == context.physicalDevice()) {
                    continue;
                }
                VkPhysicalDeviceProperties other{};
                vkGetPhysicalDeviceProperties(devices[i], &other);
                gpu.others << QString::fromUtf8(other.deviceName);
            }
        }
    }
    SystemInfo::setGpu(gpu);
    qInfo().noquote() << QStringLiteral("[vulkan] %1, driver %2, %3 MiB, %4x MSAA")
                             .arg(gpu.name, SystemInfo::driverVersionText(gpu.vendorId, gpu.driverVersion))
                             .arg(gpu.memoryBytes / (1024ull * 1024ull))
                             .arg(gpu.samples);
}

} // namespace

VulkanWindow::VulkanWindow(QVulkanInstance* instance, uint32_t apiVersion, QString shaderDir,
                           QWindow* parent)
    : QWindow(parent), m_instance(instance), m_apiVersion(apiVersion),
      m_shaderDir(std::move(shaderDir)) {
    setSurfaceType(QSurface::VulkanSurface);
    setVulkanInstance(m_instance);

    // FBIK drag ticker: the IK solve is rate-limited per call, so while the drag button is held
    // the last target is re-issued at ~60 Hz — the pose keeps catching up (and settles) even when
    // the mouse stops moving and mouse-move events stop with it. It is the SOLE solve driver.
    m_ikTimer = new QTimer(this);
    m_ikTimer->setInterval(16);
    if (qEnvironmentVariableIsSet("POSESTUDIO_IK_PRECISE_TIMER")) {
        m_ikTimer->setTimerType(Qt::PreciseTimer); // diagnostics A/B against the coarse default
    }
    connect(m_ikTimer, &QTimer::timeout, this, &VulkanWindow::onIkTick);

    // The ground button's fall (see groundFigure): free fall from rest, evaluated against real
    // elapsed time so the landing takes the same 0.45s per metre whatever the frame cadence.
    m_fall.timer = new QTimer(this);
    m_fall.timer->setInterval(16);
    connect(m_fall.timer, &QTimer::timeout, this, &VulkanWindow::onFallTick);

    // THE SOFT TAIL (vulkanwindow_ik.cpp): a soft body still moving after its drag, its fall or a
    // dial's change ticks on here, at the drags' rate, until it rests.
    m_softTail.timer = new QTimer(this);
    m_softTail.timer->setInterval(16);
    connect(m_softTail.timer, &QTimer::timeout, this, &VulkanWindow::onSoftTailTick);

    // Each view starts at its default framing (vulkanwindow_camera.cpp: the views' memory).
    for (int slot = 0; slot < kViewSlotCount; ++slot) {
        m_viewFramings[static_cast<std::size_t>(slot)] = defaultViewFraming(static_cast<ViewPreset>(slot));
    }

    m_diag = IkDiagnostics::fromEnvironment(); // null unless POSESTUDIO_IK_PERF / _BENCH is set
    m_script = IkScript::fromEnvironment();    // null unless POSESTUDIO_IK_SCRIPT is set

    // The document state's transitions surface as documentChanged (signal-to-signal forward; the
    // facade re-emits it for the window-title update).
    connect(&m_project, &ProjectState::changed, this, &VulkanWindow::documentChanged);
}

VulkanWindow::~VulkanWindow() {
    releaseVulkan();
}

Scene& VulkanWindow::scene() const {
    return m_renderer->scene();
}

QSize VulkanWindow::pixelExtent() const {
    const qreal dpr = devicePixelRatio();
    return QSize(static_cast<int>(std::lround(width() * dpr)),
                 static_cast<int>(std::lround(height() * dpr)));
}

void VulkanWindow::syncRendererExtent() {
    if (m_renderer) {
        m_renderer->notifyResize(toExtent(pixelExtent()));
        m_renderer->setUiScale(static_cast<float>(devicePixelRatio())); // may change with the screen
        requestUpdate();
    }
}

void VulkanWindow::DeferredSceneState::applyTo(VulkanRenderer& renderer) const {
    Scene& scene = renderer.scene();
    scene.setShadeMode(shadeMode);       // a mode chosen before first expose
    scene.setShowSkeleton(showSkeleton); // a skeleton toggle chosen before first expose
    scene.setLightingSettings(lighting); // any dials set before first expose
    scene.setToonSettings(toon);         // … and the cartoon renderer's settings
    scene.setLights(lightsAsShown(lights, collections)); // … and any light objects (as the Scene panel shows them)
}

void VulkanWindow::initializeVulkan() {
    if (m_initialized || m_deviceFailed) {
        return;
    }
    try {
        VkSurfaceKHR surface = m_instance->surfaceForWindow(this);
        if (surface == VK_NULL_HANDLE) {
            throw VulkanError("QVulkanInstance::surfaceForWindow returned a null surface.");
        }
        // The headset runtime's device requirements (set at startup, see setOpenXrSystem): its
        // physical device and extensions. A device that can't meet them is still a fine desktop
        // device — VR Mode is then simply unavailable, with the reason on the Preferences page.
        VulkanContextOptions options;
        if (m_xr) {
            options.preferredDevice = m_xr->vulkanPhysicalDevice(m_instance->vkInstance());
            options.extraDeviceExtensions = m_xr->vulkanDeviceExtensions();
        }
        m_context = std::make_unique<VulkanContext>(m_instance->vkInstance(), surface, m_apiVersion, options);
        publishGraphicsCard(m_instance->vkInstance(), *m_context);
        if (m_xr) {
            if (m_context->vrDeviceReady()) {
                VrSettings::setReady(true);
                VrSettings::setStatus(tr("Ready: %1 (runtime: %2). View → VR Mode puts the scene in the headset.")
                                          .arg(QString::fromStdString(m_xr->systemName()),
                                               QString::fromStdString(m_xr->runtimeName())));
                qInfo() << "[vr] headset ready:" << QString::fromStdString(m_xr->systemName());
            } else {
                VrSettings::setReady(false);
                VrSettings::setStatus(tr("The headset (%1) is driven by a GPU this viewport cannot render through, "
                                         "or that GPU lacks an extension the runtime needs — see the log.")
                                          .arg(QString::fromStdString(m_xr->systemName())));
                qWarning() << "[vr] the Vulkan device does not meet the headset runtime's requirements; VR Mode unavailable";
                m_xr = nullptr;
            }
        }
        m_appliedEnvironmentPath.clear(); // (a new Scene starts on the procedural studio)
        m_appliedEnvironmentScale = 1.0f;
        m_appliedEnvironmentCleaned.reset();
        m_renderer = std::make_unique<VulkanRenderer>(*m_context, toExtent(pixelExtent()),
                                                      m_shaderDir.toStdString());
        m_deferred.applyTo(*m_renderer);
        m_backdrop.shownOnRenderer = false; // (a fresh renderer holds no picture)
        syncBackdropImage();              // … the image backdrop chosen before it existed (or after a device loss)
        syncTracedMode(); // (a Rendered mode chosen before the renderer existed)
        m_renderer->setSelectionStyle(m_selectionStyle); // Preferences → Selection, as handed over so far
        m_renderer->setUiScale(static_cast<float>(devicePixelRatio())); // outline width in logical px
        // The view the viewport looks through, as it was left (chosen before the renderer
        // existed, or kept by releaseVulkan from the renderer that went): its framing, its
        // projection, a scene camera's lens — and the camera markers.
        applyView();
        announceView();

        // Image-based lighting: bake a real HDR panorama over the renderer's built-in procedural
        // studio — the environment the user picked before first expose, else the default. A
        // remembered file that no longer exists must not pre-empt the default. The bake runs off
        // the UI thread; the first frames render the procedural studio (from the Scene ctor)
        // until it lands.
        QString environment = m_deferred.environmentPath;
        if (environment.isEmpty() || !QFileInfo::exists(environment)) {
            environment = defaultEnvironmentPath();
        }
        beginEnvironmentBake(environment, /*autoAimKey=*/false); // startup: the authored default dials win
        m_initialized = true;

        // Drain any imports requested before the renderer existed, in request order (e.g. the
        // user hit Import while the viewport was still hidden). A bad file only drops that one
        // model, not the window. NOTE: on Windows the first expose is delivered synchronously
        // inside QMainWindow::show(), so main.cpp's command-line imports (issued after show())
        // usually find the renderer already built and run on the INTERACTIVE progress-dialog
        // path — this drain is the fallback for platforms that expose later, and for a viewport
        // that starts hidden.
        std::vector<PendingImport> queued;
        queued.swap(m_deferred.imports);
        for (const PendingImport& pending : queued) {
            if (runImport(pending, /*showProgress=*/false)) {
                requestUpdate();
            }
        }
        if (m_diag && m_diag->benchRequested()) {
            std::fprintf(stderr, "[ikbench] drained %zu queued figure(s)\n", queued.size());
            std::fflush(stderr);
        }
        if (!m_deferred.pendingPose.isEmpty()) {
            scene().loadPose(m_deferred.pendingPose.toStdString()); // onto the just-drained figure
            m_deferred.pendingPose.clear();
            requestUpdate();
        }
        if (m_diag && m_diag->benchRequested()) {
            QTimer::singleShot(1500, this, &VulkanWindow::startBench); // after the first frames
        }
        if (m_script) {
            QTimer::singleShot(1500, this, &VulkanWindow::startScript);
        }
        // POSESTUDIO_VR_AUTOSTART=1: straight into VR Mode once the first frames are up — the
        // developer lever for exercising the session with no menu clicks (and for a launch that
        // goes directly to the headset). With no headset it only LOGS: the menu path's "cannot
        // start" dialog is modal, and raised from inside the command-line import's progress loop
        // it would hold the import (and a scripted run) until someone dismissed it.
        if (qEnvironmentVariableIsSet("POSESTUDIO_VR_AUTOSTART")) {
            QTimer::singleShot(1500, this, [this]() {
                if (!m_xr) {
                    qInfo() << "[vr] autostart: no headset —" << VrSettings::status();
                } else if (!setVrMode(true)) {
                    qInfo() << "[vr] autostart: VR Mode did not start";
                }
            });
        }
    } catch (const VulkanError& e) {
        // Leave the surface intact (Qt owns it) but mark the device as failed so we don't retry
        // every expose. The container just shows the clear-color-less window.
        failDevice("Viewport initialisation", e);
    }
}

void VulkanWindow::failDevice(const char* stage, const VulkanError& error) {
    // Every device-loss site (init, a frame's VK_CHECK after a driver reset/TDR, the environment
    // upload's queued slot, a cartoon map's upload, a VR frame) ends here: the interaction state
    // machines must reset with the
    // renderer they acted on, or a drag/settle/fall/joint mouse mode outlives its figure and the
    // mode's badge stays lit over a dead viewport.
    releaseVulkan();
    m_deviceFailed = true;
    qCritical() << "[Vulkan]" << stage << "failed; viewport disabled:" << error.what();
    notifyJointTransform(); // the figure went with the renderer: the joint page empties
    notifyMaterialView();   // ... and the Materials tab
}

void VulkanWindow::releaseVulkan() {
    cancelHairShade();     // a hair's shading bake under way is for a model that is going
    stopTraced(QString()); // the Rendered mode's engine reads the scene's images: ended before they go
    // VR Mode first: its session holds swapchain images on the device, and its wait thread
    // must be gone before the renderer it renders through.
    stopVr(QString());
    // Every interaction state machine dies with the renderer it acted on — nothing is left to
    // settle or commit. ALL of each one's state goes, or a renderer rebuilt later (on a re-created
    // surface) inherits a phantom: a drag whose eventual release would settle-and-commit against
    // a pre-teardown pose, a fall flagged as a landed "soft tail" that would keep the next Ground
    // drop from falling, an open bracket whose snapshot is of a figure that is gone. The pointer
    // state clears with them: a later press must start clean.
    const bool hadScene = m_renderer != nullptr;
    storeViewFraming(); // (the view's framing lives on the renderer's camera while it is shown)
    m_ik = IkDragState{};
    m_pointer = PointerState{};
    m_lightDrag = LightDrag{}; // (a marker's drag; an open light EDIT stays — the lights are remembered, not the renderer's)
    m_pinDrag = PinPointDrag{}; // (a joined pin's marker: its figure goes with the renderer)
    m_transformEdit = false;   // (an open dial edit dies with the figure it turned)
    m_editStaticModel = -1;
    for (bool& valid : m_dialAskedValid) {
        valid = false;
    }
    m_preEditPose.clear();
    m_materialEdit = false; // (... and an open material edit with its object)
    m_materialEditModel = -1;
    m_preEditMaterials.clear();
    const bool modalWasOn = m_modal.kind >= 0;
    m_modal = JointModal{};
    if (modalWasOn) {
        emit jointModalChanged(-1); // the joint the mouse turned is going away with the renderer
    }
    if (m_fall.timer) {
        m_fall.timer->stop(); // the figure is going away with the renderer (and its landing bounce)
    }
    QTimer* const fallTimer = m_fall.timer;
    m_fall = GroundFall{};
    m_fall.timer = fallTimer;
    if (m_softTail.timer) {
        m_softTail.timer->stop(); // (the figures it ticked go with the renderer)
    }
    m_softTail.figures.clear();
    if (m_ikTimer) {
        m_ikTimer->stop();
    }
    // The models a delete parked in the history own device buffers too: they go while the
    // device is still there (the entries stay, empty).
    releaseParkedModels();
    // Order matters: the renderer waits for the device to idle in its destructor, so it
    // must go before the context (which owns the device).
    m_renderer.reset();
    m_context.reset();
    m_initialized = false;
    if (hadScene) {
        // The models went with the renderer and nothing re-imports them: the history's entries
        // index models that no longer exist, and the document's path names a file this window
        // no longer shows — a renderer rebuilt on a re-created surface starts on an empty scene,
        // and File → Save would have written that over the project. As after File → New.
        m_undoStack.clear();
        m_redoStack.clear();
        setProjectPath(QString());
        setProjectClean();
    }
}

bool VulkanWindow::runImport(const PendingImport& import, bool showProgress) {
    // All the parse/decode/upload orchestration (and its progress UI) lives in the Qt-facing
    // import services, keeping both the importers and the renderer core Qt-free. The skeleton
    // overlay stays hidden after a figure import; a drag on a joint still grabs it (full-body
    // IK — picking is independent of the overlay).
    // How long the whole import took, by kind and file type, for the session's log — and, while
    // it runs, the name a hang or a crash is reported under (perflog.h).
    PerfLog::Scope timed(import.kind == PendingImport::Kind::Figure ? "import.figure"
                         : import.kind == PendingImport::Kind::Splat ? "import.splat" : "import.model", 0.0);
    timed.setNote(QFileInfo(import.path).suffix().toLower().toStdString());
    bool ok = false;
    switch (import.kind) {
    case PendingImport::Kind::Obj:
        ok = ModelImportService::importInto(*m_renderer, import.path, showProgress);
        break;
    case PendingImport::Kind::Figure:
        // A native WEARABLE — a figure made to be fitted onto another (hair) — is no figure to add:
        // it is fitted onto the figure being posed, as an object of its own attached to her
        // (vulkanwindow_hair.cpp), from every route that ends here (File → Import, a double-click
        // in a library, the command line). True when the scene changed.
        if (WearableInfo wearable; isWearableFile(import.path, &wearable)) {
            ok = fitHairFile(import.path, showProgress, &wearable);
            break;
        }
        // A MATERIAL PRESET (an object's named surfaces) is no figure either: it is put on what is
        // in the scene (vulkanwindow_materialpreset.cpp) — its own undo step, its own document mark.
        if (import.path.endsWith(QStringLiteral(".duf"), Qt::CaseInsensitive) && isMaterialPresetFile(import.path.toStdString())) {
            QString     why;
            int         missing = 0;
            QStringList notes;
            const bool  applied = applyMaterialPreset(import.path, &why, &missing, nullptr, &notes);
            if (!applied) {
                reportImportFailure(showProgress, tr("Material Preset Not Applied"), import.path, why);
            } else if (showProgress && (missing > 0 || !notes.isEmpty())) {
                QStringList said;
                if (missing > 0) {
                    said << tr("%n texture file(s) of the preset could not be used: not found under the content folders, nor by name "
                               "beside the preset or in its library - or found, and not readable as an image. Those slots were left "
                               "empty.", nullptr, missing);
                }
                said << notes;
                QMessageBox::information(importDialogParent(), tr("Material Preset"), said.join(QStringLiteral("\n\n")));
            }
            requestUpdate();
            return applied; // (true when the scene changed; its own undo entry marked the document)
        }
        // (By extension: a native figure file, or a rigged character in an interchange file —
        // FBX, glTF / GLB, USD — conformed to the rig standard on the way in, see
        // riggedimportservice.h.)
        ok = ImportFormats::isRiggedFile(import.path)
                 ? RiggedImportService::importInto(*m_renderer, import.path, showProgress)
                 : FigureImportService::importInto(*m_renderer, import.path, showProgress);
        break;
    case PendingImport::Kind::Splat:
        ok = SplatImportService::importInto(*m_renderer, import.path, showProgress);
        break;
    }
    if (ok) {
        markProjectDirty(); // a new model is a document change
    }
    return ok;
}

VulkanWindow::PendingImport::Kind VulkanWindow::importKindOf(const QString& path) {
    switch (ImportFormats::routeOf(path)) {
    case ImportFormats::Route::Splat:
        return PendingImport::Kind::Splat;
    case ImportFormats::Route::Model:
        return PendingImport::Kind::Obj;
    default:
        return PendingImport::Kind::Figure;
    }
}

void VulkanWindow::importOrQueue(PendingImport import) {
    if (m_deviceFailed) {
        qWarning() << "[viewport] Ignoring import; Vulkan is unavailable:" << import.path;
        return;
    }
    // ABSOLUTE from here on, for every route (the menus and the Asset Manager hand over absolute
    // paths; the command line may not: `PoseStudio hero.fbx`). A relative path has no folder to
    // the readers, so the textures lying right beside the file were "not found" (the texture
    // search starts in the file's own folder), and the path was saved into the project as
    // written — a project that opened only from that working directory.
    // (A path that is absolute already is left exactly as it was handed over: the import
    // services' own rule, ImportFormats::absolutePath.)
    import.path = ImportFormats::absolutePath(import.path);
    if (!m_renderer) {
        m_deferred.imports.push_back(std::move(import)); // loaded once initializeVulkan() builds the renderer
        return;
    }
    // The new model becomes the selection (and, for a figure, the active posing target): a
    // release settle still ticking, a fall, or an open dial edit would retarget to it and commit
    // the previous figure's snapshot against the new figure's index — close them first.
    closeOpenPoseEdits();
    if (runImport(import, /*showProgress=*/true)) {
        requestUpdate();
    }
}

void VulkanWindow::importObj(const QString& path) {
    importOrQueue({PendingImport::Kind::Obj, path});
}

void VulkanWindow::importFigure(const QString& path) {
    importOrQueue({PendingImport::Kind::Figure, path});
}

void VulkanWindow::importSplat(const QString& path) {
    importOrQueue({PendingImport::Kind::Splat, path});
}

bool VulkanWindow::hasPosableFigure() const {
    return m_renderer && scene().hasPosableFigure();
}

void VulkanWindow::setShadeMode(int mode) {
    if (m_announcedShadeMode == mode) {
        return; // only a real change is announced (the strip mirrors the signal)
    }
    m_deferred.shadeMode = mode; // remembered so a mode chosen before first expose still applies
    withRenderer([mode](VulkanRenderer& r) { r.scene().setShadeMode(mode); });
    m_announcedShadeMode = mode;
    emit shadeModeChanged(mode);
    syncTracedMode(); // the Rendered row starts the render engine's viewport render; any other ends it
}

void VulkanWindow::setSelectionOutline(const QColor& color, float opacity) {
    m_selectionStyle.outlineColor = selectionColorFromSrgb8(color.red(), color.green(), color.blue());
    m_selectionStyle.outlineOpacity = std::clamp(opacity, 0.0f, 1.0f);
    withRenderer([this](VulkanRenderer& r) { r.setSelectionStyle(m_selectionStyle); });
}

void VulkanWindow::setJointHighlight(const QColor& color, float opacity) {
    m_selectionStyle.jointColor = selectionColorFromSrgb8(color.red(), color.green(), color.blue());
    m_selectionStyle.jointOpacity = std::clamp(opacity, 0.0f, 1.0f);
    withRenderer([this](VulkanRenderer& r) { r.setSelectionStyle(m_selectionStyle); });
}

void VulkanWindow::setJointHover(const QColor& color, float opacity) {
    m_selectionStyle.hoverColor = selectionColorFromSrgb8(color.red(), color.green(), color.blue());
    m_selectionStyle.hoverOpacity = std::clamp(opacity, 0.0f, 1.0f);
    if (m_selectionStyle.hoverOpacity <= 0.0f) {
        clearJointHover(); // (switched off: no joint stays marked for when it comes back)
    }
    withRenderer([this](VulkanRenderer& r) { r.setSelectionStyle(m_selectionStyle); });
}

void VulkanWindow::setShowSkeleton(bool on) {
    m_deferred.showSkeleton = on; // remembered so a toggle before first expose still applies
                                  // (ViewportWidget de-duplicates: it must know whether to signal)
    withRenderer([on](VulkanRenderer& r) { r.scene().setShowSkeleton(on); });
}

bool VulkanWindow::showSkeleton() const {
    return m_deferred.showSkeleton;
}

void VulkanWindow::applySoftBodySettings() {
    // (The Soft Body Physics tab has written the engine's switches and dials already
    // (scene/softbodysettings.h): every figure is re-posed with them — and a figure whose hair a
    // dial woke is handed to the soft tail, which ticks the hair into the rest the dial gives it:
    // Armature::applySoftBodySettings.)
    if (!m_renderer) {
        return;
    }
    for (const int index : scene().applySoftBodySettings()) {
        continueSoftBody(index, 3); // (ticked at least that far: the hair is still asleep until its first step)
    }
    requestUpdate();
}

void VulkanWindow::exposeEvent(QExposeEvent*) {
    if (isExposed()) {
        initializeVulkan();
        syncRendererExtent(); // expose events report the current size too
    }
}

void VulkanWindow::resizeEvent(QResizeEvent*) {
    syncRendererExtent();
}

bool VulkanWindow::event(QEvent* e) {
    switch (e->type()) {
    case QEvent::UpdateRequest:
        renderFrame();
        return true;
    case QEvent::PlatformSurface:
        // The surface is about to disappear (window closing/reparenting). Tear the
        // Vulkan objects down now, while the surface they reference is still valid.
        if (static_cast<QPlatformSurfaceEvent*>(e)->surfaceEventType() ==
            QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
            releaseVulkan();
        }
        break;
    case QEvent::Leave:
        clearJointHover(); // (the pointer has left the viewport: nothing in it is under it)
        break;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseMove:
    case QEvent::Wheel:
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
    case QEvent::FocusOut:
        // (FocusOut with them: focusOutEvent keeps what the joint mouse mode made and clears the
        // button mask, and a real focus change in the middle of a script's `modal` section ended
        // the mode under it.)
        // A scripted test drives the gestures itself (POSESTUDIO_IK_SCRIPT) and runs on a desktop
        // in use: real input that happens to reach the window is not part of it. A wheel notch
        // from the user's own scrolling, the cursor merely passing over the window, dollied the
        // camera under a scripted drag — the drag's target jumped with the view's scale (a 14cm
        // "pop" no rerun reproduced) and every later shot of the script was framed differently.
        if (m_script) {
            e->accept();
            return true;
        }
        break;
    default:
        break;
    }
    return QWindow::event(e);
}

void VulkanWindow::renderFrame() {
    if (!m_renderer || !isExposed()) {
        return;
    }
    // Event-driven rendering: a frame is drawn only when something requested one (input, imports,
    // pose edits, shade-mode/lighting changes, expose/resize — every state change already calls
    // requestUpdate()). The old continuous requestUpdate() here redrew at full swap rate even when
    // idle, keeping the GPU busy and (with FIFO/vsync present) throttling the whole GUI thread.
    // drawFrame() returns true only when the swapchain was just rebuilt (or the frame skipped
    // mid-rebuild) and one follow-up frame is needed to reflect the new size.
    // How long the frame holds this thread — the session's log sums it (perflog.h), and an
    // error report says how the viewport ran. Whatever way the frame ends.
    struct FrameClock {
        std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
        ~FrameClock() {
            PerfLog::frame(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
        }
    } frameClock;
    syncKeptAims();         // the cameras that keep their aim turn to their target as it stands (scenecamera.h)
    tracedTick();           // the Rendered mode: what changed goes to the engine; its picture or the PBR shading shows
    syncToonMaps();         // the Cartoon Shaded mode: the cartoon maps the scene lacks are put in the making
    notifyJointTransform(); // the joint page follows whatever this frame is about to show
    notifyMaterialView();   // ... and the Materials tab (the selection, the zone, a material edit)
    notifyLights();         // ... and the Lights tab (the list, the selected light)
    notifyCameras();        // ... and the Properties tab (the list, the camera selected, the one looked through)
    notifyOutline();        // ... and the Scene panel (the objects, their places, the selection)
    try {
        // A fitted hair's shading follows its cut-outs, baked in the background: here, where every
        // way a material changes ends up (the tab, a preset, a file, Undo, a project).
        syncHairShade();
        const bool perfFrame = m_diag && (m_ik.dragging || m_ik.settling);
        const qint64 f0 = perfFrame ? m_diag->frameBegin() : 0;
        if (m_renderer->drawFrame()) {
            requestUpdate();
        }
        if (g_gpuPerf.on) {
            gpuPerfFrame(*m_renderer, size());
            requestUpdate(); // continuous frames while the readout runs
        }
        if (perfFrame) {
            m_diag->frameEnd(f0);
        }
        if (m_script) {
            scriptFrameRendered(); // a `shot` waiting for its frame
        }
    } catch (const VulkanError& e) {
        // Runtime VK_CHECK failure (e.g. VK_ERROR_DEVICE_LOST after a driver reset/TDR): tear the
        // renderer down and stop scheduling frames, rather than letting the exception escape
        // Qt's event loop and abort the whole app.
        failDevice("Rendering", e);
    }
}

} // namespace pose
