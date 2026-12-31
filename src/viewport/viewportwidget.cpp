// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file viewportwidget.cpp
 * @brief Implementation of the viewport widget facade. See viewportwidget.h.
 */

#include "viewportwidget.h"

#include <QMessageBox>

#include "jointmodalinput.h"
#include "openxrsystem.h" // the headset's Vulkan requirements, negotiated before the instance (vr/)
#include "scene/jointtransform.h"
#include "scene/materialparams.h"
#include "rendering/selectionstyle.h" // kJointHighlightDefaultOpacity
#include "renderscene.h"              // RenderSceneHolder (captureRenderScene)
#include "selectionsettings.h"
#include "viewportstrip.h"
#include "vrsettings.h"
#include "vulkanwindow.h"

#include <QApplication>
#include <QByteArrayList>
#include <QColor>
#include <QCoreApplication>
#include <QDebug>
#include <QEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QTextEdit>

#include "dragnumberbox.h"
#include <QWindow>
#include <QHideEvent>
#include <QLabel>
#include <QMoveEvent>
#include <QResizeEvent>
#include <QShowEvent>
#include <QVBoxLayout>
#include <QVersionNumber>
#include <QVulkanInstance>

#include <vulkan/vulkan.h>

#include <algorithm>
#include <string>

namespace pose {

namespace {
// Single source of truth for the Vulkan version the app targets. 1.1 is supported by
// effectively every current driver and is enough for VMA's dedicated-allocation path.
// Bump here (and nowhere else) when the renderer starts relying on newer core features.
constexpr uint32_t kVulkanApiVersion = VK_API_VERSION_1_1;
} // namespace

ViewportWidget::ViewportWidget(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_instance = std::make_unique<QVulkanInstance>();
    uint32_t apiVersion = kVulkanApiVersion;

    // VR (opt-in, Preferences → VR): the headset runtime dictates instance extensions, a device
    // and an API version range BEFORE the instance exists, so it is consulted here, first. Every
    // failure is a normal outcome reported to the Preferences page; the viewport is the same
    // without it. Off by default because connecting to a runtime at every launch would start
    // SteamVR for people who never wear a headset.
    if (VrSettings::isEnabled()) {
        std::string reason;
        m_xr = OpenXrSystem::create(reason);
        if (!m_xr) {
            VrSettings::setStatus(QString::fromStdString(reason));
            qInfo() << "[vr] unavailable:" << QString::fromStdString(reason);
        } else if (m_xr->maxVulkanApiVersion() < kVulkanApiVersion) {
            VrSettings::setStatus(tr("The OpenXR runtime (%1) supports only Vulkan %2.%3; this viewport needs 1.1.")
                                      .arg(QString::fromStdString(m_xr->runtimeName()))
                                      .arg(VK_API_VERSION_MAJOR(m_xr->maxVulkanApiVersion()))
                                      .arg(VK_API_VERSION_MINOR(m_xr->maxVulkanApiVersion())));
            m_xr.reset();
        } else {
            apiVersion = std::max(kVulkanApiVersion, m_xr->minVulkanApiVersion());
            QByteArrayList extensions;
            for (const std::string& name : m_xr->vulkanInstanceExtensions()) {
                extensions << QByteArray::fromStdString(name);
            }
            m_instance->setExtensions(extensions); // Qt adds its own surface extensions on top
            VrSettings::setStatus(tr("Headset found: %1 (runtime: %2) — waiting for the viewport.")
                                      .arg(QString::fromStdString(m_xr->systemName()),
                                           QString::fromStdString(m_xr->runtimeName())));
        }
    } else {
        VrSettings::setStatus(tr("VR support is off. Turn it on and restart PoseStudio to use VR Mode."));
    }
    VrSettings::setReady(false); // the window reports readiness once the device exists

    m_instance->setApiVersion(QVersionNumber(static_cast<int>(VK_API_VERSION_MAJOR(apiVersion)),
                                             static_cast<int>(VK_API_VERSION_MINOR(apiVersion))));
#ifndef NDEBUG
    // Standard validation layer in debug builds; QVulkanInstance routes its messages to
    // qDebug() automatically. Released builds skip it for performance.
    m_instance->setLayers({QByteArrayLiteral("VK_LAYER_KHRONOS_validation")});
#endif

    if (!m_instance->create()) {
        auto* message = new QLabel(
            tr("3D viewport unavailable.\n\n"
               "Could not create a Vulkan instance — check that your GPU supports Vulkan "
               "and that your graphics drivers are up to date."),
            this);
        message->setAlignment(Qt::AlignCenter);
        message->setWordWrap(true);
        layout->addWidget(message);
        qCritical() << "[Vulkan] QVulkanInstance::create() failed, error code"
                    << m_instance->errorCode();
        m_instance.reset();
        if (m_xr) {
            // (The headset was found, but there is no viewport to show in it: the status must not
            // go on reading "waiting for the viewport" on the Preferences page for the session.)
            m_xr.reset();
            VrSettings::setStatus(tr("The 3D viewport is unavailable on this machine (no Vulkan), so VR Mode cannot start."));
        }
        return;
    }

    // Compiled shaders are mirrored next to the executable by the build (cmake/Shaders.cmake).
    const QString shaderDir = QCoreApplication::applicationDirPath() + QStringLiteral("/shaders");

    // The instance exists: did it take every extension the headset runtime asked for? Qt drops
    // the ones the driver lacks silently, and a runtime short of one cannot drive the device.
    if (m_xr) {
        const QByteArrayList enabled = m_instance->extensions();
        for (const std::string& name : m_xr->vulkanInstanceExtensions()) {
            if (!enabled.contains(QByteArray::fromStdString(name))) {
                VrSettings::setStatus(tr("This GPU driver lacks a Vulkan instance extension the headset runtime "
                                         "needs (%1).")
                                          .arg(QString::fromStdString(name)));
                qWarning() << "[vr] instance extension unavailable:" << QString::fromStdString(name);
                m_xr.reset();
                break;
            }
        }
    }

    m_window = new VulkanWindow(m_instance.get(), apiVersion, shaderDir);
    m_window->setOpenXrSystem(m_xr.get()); // before the first expose builds the device
    connect(m_window, &VulkanWindow::vrModeChanged, this, &ViewportWidget::vrModeChanged);
    connect(m_window, &VulkanWindow::vrError, this, &ViewportWidget::vrError);
    // Signal-to-signal forward: undo/redo restoring a lighting state surfaces on the facade,
    // where the Environment panel listens.
    connect(m_window, &VulkanWindow::lightingRestored, this, &ViewportWidget::lightingRestored);
    connect(m_window, &VulkanWindow::toonRestored, this, &ViewportWidget::toonRestored);
    connect(m_window, &VulkanWindow::postRestored, this, &ViewportWidget::postRestored);
    // ... and likewise the selected joint's transform changing, for the Properties tab's joint page.
    connect(m_window, &VulkanWindow::jointTransformChanged, this, &ViewportWidget::jointTransformChanged);
    // ... and the Materials tab's view of the selected object changing.
    connect(m_window, &VulkanWindow::materialViewChanged, this, &ViewportWidget::materialViewChanged);
    // ... and the Lights tab's: the light objects, the selected light.
    connect(m_window, &VulkanWindow::lightsChanged, this, &ViewportWidget::lightsChanged);
    // ... and the Properties tab's: the scene cameras, the camera selected, the one looked through.
    connect(m_window, &VulkanWindow::camerasChanged, this, &ViewportWidget::camerasChanged);
    connect(m_window, &VulkanWindow::sceneOutlineChanged, this, &ViewportWidget::sceneOutlineChanged);
    // The scripted test's hooks (viewportwidget_testhooks.cpp): `uishot`, `ui`, `app`, `windowsize`.
    // Nothing but a running script emits their signals.
    if (m_window->scriptRunning()) {
        connectScriptHooks();
    }
    // THE JOINT MOUSE MODE's input wherever it lands (see jointmodalinput.h): on with the mode,
    // off when it ends.
    m_modalInput = new JointModalInput(m_window, this);
    connect(m_window, &VulkanWindow::jointModalChanged, this,
            [this](int kind) { m_modalInput->setActive(kind >= 0); });
    connect(m_window, &VulkanWindow::preferencesRequested, this, &ViewportWidget::preferencesRequested);
    connect(m_window, &VulkanWindow::libraryOperationRequested, this, &ViewportWidget::libraryOperationRequested);
    connect(m_window, &VulkanWindow::renderWindowRequested, this, &ViewportWidget::renderWindowRequested);
    // Same forward for the document state: the main window's title listens on the facade.
    connect(m_window, &VulkanWindow::documentChanged, this, &ViewportWidget::documentChanged);
    // ... and for the skeleton overlay when the window itself turns it off (a scene reset).
    connect(m_window, &VulkanWindow::showSkeletonChanged, this, &ViewportWidget::skeletonVisibilityChanged);
    connect(m_window, &VulkanWindow::environmentRestored, this, &ViewportWidget::environmentRestored);
    connect(m_window, &VulkanWindow::backdropImageRestored, this, &ViewportWidget::backdropImageRestored);
    connect(m_window, &VulkanWindow::backdropImageFailed, this, &ViewportWidget::backdropImageFailed);
    m_container = QWidget::createWindowContainer(m_window, this);
    m_container->setFocusPolicy(Qt::StrongFocus); // so the viewport can receive wheel/keys
    layout->addWidget(m_container);

    createStrip(); // the floating control strip in the top-right corner

    // ONE filter, on the application (eventFilter): for the key that must work wherever the focus
    // is — Esc leaves VR Mode, or deselects — and for the main window's moves, resizes and
    // activations, which the floating strip follows (a child's own moveEvent does not fire when
    // the whole application window is dragged).
    QCoreApplication::instance()->installEventFilter(this);
}

void ViewportWidget::importObj(const QString& path) {
    withWindow([&](VulkanWindow& w) { w.importObj(path); });
}

void ViewportWidget::importFigure(const QString& path) {
    withWindow([&](VulkanWindow& w) { w.importFigure(path); });
}

void ViewportWidget::importSplat(const QString& path) {
    withWindow([&](VulkanWindow& w) { w.importSplat(path); });
}

bool ViewportWidget::hasPosableFigure() const {
    return m_window && m_window->hasPosableFigure();
}

bool ViewportWidget::savePose(const QString& path) {
    return m_window && m_window->savePose(path);
}

bool ViewportWidget::loadPose(const QString& path) {
    return m_window && m_window->loadPose(path);
}

bool ViewportWidget::saveProjectFile(const QString& path, QString* reason) {
    if (reason != nullptr) {
        reason->clear();
    }
    return m_window && m_window->saveProjectFile(path, reason);
}

int ViewportWidget::loadProjectFile(const QString& path,
                                    const std::map<std::string, std::string>& recovered,
                                    std::vector<std::string>& missing, std::string& error) {
    if (!m_window) {
        error = tr("The viewport is not available.").toStdString();
        return -1;
    }
    return m_window->loadProjectFile(path, recovered, missing, error);
}

bool ViewportWidget::awaitingRenderer() const {
    return m_window && !m_window->rendererReady();
}

QString ViewportWidget::projectPath() const {
    return m_window ? m_window->projectPath() : QString();
}

void ViewportWidget::setProjectPath(const QString& path) {
    withWindow([path](VulkanWindow& w) { w.setProjectPath(path); });
}

bool ViewportWidget::isProjectDirty() const {
    return m_window && m_window->isProjectDirty();
}

void ViewportWidget::setProjectClean() {
    withWindow([](VulkanWindow& w) { w.setProjectClean(); });
}

void ViewportWidget::markProjectDirty() {
    withWindow([](VulkanWindow& w) { w.markProjectDirty(); });
}

void ViewportWidget::setShadeMode(int mode) {
    withWindow([mode](VulkanWindow& w) { w.setShadeMode(mode); });
}

void ViewportWidget::deleteSelectedObject() {
    withWindow([](VulkanWindow& w) { w.deleteSelectedObject(); });
}

void ViewportWidget::resetToEmptyScene() {
    withWindow([](VulkanWindow& w) { w.resetToEmptyScene(); });
}

void ViewportWidget::resetSelectedJoint() {
    withWindow([](VulkanWindow& w) { w.resetSelectedJoint(); });
}

void ViewportWidget::resetSelectedLimb() {
    withWindow([](VulkanWindow& w) { w.resetSelectedLimb(); });
}

void ViewportWidget::resetPose() {
    withWindow([](VulkanWindow& w) { w.resetPose(); });
}

void ViewportWidget::mirrorPose() {
    withWindow([](VulkanWindow& w) { w.mirrorPose(); });
}

void ViewportWidget::mirrorSelectedLimb() {
    withWindow([](VulkanWindow& w) { w.mirrorSelectedLimb(); });
}

std::vector<SceneLight> ViewportWidget::lights() const {
    return m_window ? m_window->lights() : std::vector<SceneLight>();
}

int ViewportWidget::selectedLight() const {
    return m_window ? m_window->selectedLight() : -1;
}

void ViewportWidget::selectLight(int index) {
    withWindow([index](VulkanWindow& w) { w.selectLight(index); });
}

int ViewportWidget::addLight(LightKind kind) {
    return m_window ? m_window->addLight(kind) : -1;
}

void ViewportWidget::removeLight(int index) {
    withWindow([index](VulkanWindow& w) { w.removeLight(index); });
}

bool ViewportWidget::beginLightEdit() {
    return m_window && m_window->beginLightEdit();
}

void ViewportWidget::setLight(int index, const SceneLight& light) {
    if (m_window) {
        m_window->setLight(index, light);
    }
}

void ViewportWidget::endLightEdit() {
    withWindow([](VulkanWindow& w) { w.endLightEdit(); });
}

void ViewportWidget::aimLightAtSubject(int index) {
    withWindow([index](VulkanWindow& w) { w.aimLightAtSubject(index); });
}

std::vector<SceneCamera> ViewportWidget::cameras() const {
    return m_window ? m_window->cameras() : std::vector<SceneCamera>();
}

OutlineView ViewportWidget::outlineView() {
    return m_window ? m_window->outlineView() : OutlineView{};
}

OutlineSelection ViewportWidget::selectedOutlineItem() const {
    return m_window ? m_window->selectedOutlineItem() : OutlineSelection{};
}

std::vector<OutlineBone> ViewportWidget::outlineBones(int model) const {
    return m_window ? m_window->outlineBones(model) : std::vector<OutlineBone>{};
}

void ViewportWidget::selectOutlineItem(OutlineKind kind, int id, int bone) {
    withWindow([=](VulkanWindow& w) { w.selectOutlineItem(kind, id, bone); });
}

void ViewportWidget::selectOutlineBones(int model, int primary, const std::vector<int>& others) {
    withWindow([&](VulkanWindow& w) { w.selectOutlineBones(model, primary, others); });
}

void ViewportWidget::clearOutlineSelection() {
    withWindow([](VulkanWindow& w) { w.clearOutlineSelection(); });
}

int ViewportWidget::addOutlineCollection() {
    return m_window ? m_window->addOutlineCollection() : -1;
}

void ViewportWidget::renameOutlineItem(OutlineKind kind, int id, const QString& name) {
    withWindow([&](VulkanWindow& w) { w.renameOutlineItem(kind, id, name); });
}

void ViewportWidget::removeOutlineCollection(int id) {
    withWindow([id](VulkanWindow& w) { w.removeOutlineCollection(id); });
}

void ViewportWidget::setOutlineHidden(OutlineKind kind, int id, bool forRender, bool hidden) {
    withWindow([=](VulkanWindow& w) { w.setOutlineHidden(kind, id, forRender, hidden); });
}

void ViewportWidget::setOutlineHiddenOf(const std::vector<OutlineRef>& rows, bool forRender, bool hidden) {
    withWindow([&](VulkanWindow& w) { w.setOutlineHiddenOf(rows, forRender, hidden); });
}

void ViewportWidget::setOutlineSwitchOf(const std::vector<OutlineRef>& rows, OutlineSwitch which, bool off) {
    withWindow([&](VulkanWindow& w) { w.setOutlineSwitchOf(rows, which, off); });
}

void ViewportWidget::deleteOutlineItems(const std::vector<OutlineRef>& rows) {
    withWindow([&](VulkanWindow& w) { w.deleteOutlineItems(rows); });
}

void ViewportWidget::arrangeOutline(const std::vector<OutlinePlacement>& placements) {
    withWindow([&](VulkanWindow& w) { w.arrangeOutline(placements); });
}

void ViewportWidget::deleteOutlineItem(OutlineKind kind, int id) {
    withWindow([=](VulkanWindow& w) { w.deleteOutlineItem(kind, id); });
}

void ViewportWidget::lookThroughCamera(int index) {
    withWindow([index](VulkanWindow& w) { w.selectView(ViewPreset::Camera, index); });
}

int ViewportWidget::shownCamera() const {
    return m_window ? m_window->shownCamera() : -1;
}

void ViewportWidget::showCamera(int index) {
    withWindow([index](VulkanWindow& w) { w.showCamera(index); });
}

int ViewportWidget::viewCamera() const {
    return m_window ? m_window->viewCamera() : -1;
}

bool ViewportWidget::sceneHasOwnLight() const {
    return m_window ? m_window->sceneHasOwnLight() : true;
}

int ViewportWidget::addCamera() {
    return m_window ? m_window->addCamera() : -1;
}

int ViewportWidget::createPrimitive(int kind) {
    if (!m_window || kind < 0 || kind >= kPrimitiveKindCount) {
        return -1;
    }
    return m_window->createPrimitive(static_cast<PrimitiveKind>(kind));
}

int ViewportWidget::createNull() {
    return m_window ? m_window->createNull() : -1;
}

void ViewportWidget::removeCamera(int index) {
    withWindow([index](VulkanWindow& w) { w.removeCamera(index); });
}

bool ViewportWidget::beginCameraEdit() {
    return m_window && m_window->beginCameraEdit();
}

void ViewportWidget::setCamera(int index, const SceneCamera& camera) {
    if (m_window) {
        m_window->setCamera(index, camera);
    }
}

void ViewportWidget::endCameraEdit() {
    withWindow([](VulkanWindow& w) { w.endCameraEdit(); });
}

void ViewportWidget::aimCameraAtSubject(int index) {
    withWindow([index](VulkanWindow& w) { w.aimCameraAtSubject(index); });
}

void ViewportWidget::setCameraKeepAimed(int index, bool on) {
    withWindow([index, on](VulkanWindow& w) { w.setCameraKeepAimed(index, on); });
}

void ViewportWidget::focusCameraOnSubject(int index) {
    withWindow([index](VulkanWindow& w) { w.focusCameraOnSubject(index); });
}

JointTransform ViewportWidget::jointTransform() const {
    return m_window ? m_window->jointTransform() : JointTransform{};
}

bool ViewportWidget::beginJointTransformEdit() {
    return m_window && m_window->beginJointTransformEdit();
}

void ViewportWidget::setFigurePosition(int axis, double cm) {
    withWindow([axis, cm](VulkanWindow& w) { w.setFigurePosition(axis, cm); });
}

void ViewportWidget::setFigureRotation(int axis, double degrees) {
    withWindow([axis, degrees](VulkanWindow& w) { w.setFigureRotation(axis, degrees); });
}

void ViewportWidget::setFigureScale(int axis, double pct) {
    withWindow([axis, pct](VulkanWindow& w) { w.setFigureScale(axis, pct); });
}

ObjectDimensions ViewportWidget::objectDimensions() const {
    return m_window ? m_window->objectDimensions() : ObjectDimensions{};
}

void ViewportWidget::setObjectSize(int axis, double metres) {
    withWindow([axis, metres](VulkanWindow& w) { w.setObjectSize(axis, metres); });
}

MaterialView ViewportWidget::materialView() const {
    return m_window ? m_window->materialView() : MaterialView{};
}

void ViewportWidget::setMaterialZone(int zone) {
    withWindow([zone](VulkanWindow& w) { w.setMaterialZone(zone); });
}

bool ViewportWidget::beginMaterialEdit() {
    return m_window && m_window->beginMaterialEdit();
}

void ViewportWidget::setMaterialZones(const std::vector<int>& zones, int active) {
    withWindow([&zones, active](VulkanWindow& w) { w.setMaterialZones(zones, active); });
}

void ViewportWidget::editSelectedMaterials(const MaterialEdit& edit) {
    withWindow([&edit](VulkanWindow& w) { w.editSelectedMaterials(edit); });
}

void ViewportWidget::editMaterials(const std::vector<int>& zones, const MaterialEdit& edit) {
    withWindow([&zones, &edit](VulkanWindow& w) { w.editMaterials(zones, edit); });
}

void ViewportWidget::endMaterialEdit() {
    withWindow([](VulkanWindow& w) { w.endMaterialEdit(); });
}

void ViewportWidget::resetSelectedMaterial(bool allZones) {
    withWindow([allZones](VulkanWindow& w) { w.resetSelectedMaterial(allZones); });
}

bool ViewportWidget::setMaterialTexture(MaterialMap map, const QString& source) {
    return m_window && m_window->setMaterialTexture(map, source);
}

std::shared_ptr<const DecodedImage> ViewportWidget::materialSlotImage(MaterialMap map, int* channel) const {
    return m_window ? m_window->materialSlotImage(map, channel) : nullptr;
}

bool ViewportWidget::saveMaterialFile(const QString& path, bool copyTextures, QString* error, MaterialSaveReport* report) {
    if (m_window) {
        return m_window->saveMaterialFile(path, copyTextures, error, report);
    }
    if (error != nullptr) {
        *error = tr("The viewport is not available.");
    }
    return false;
}

QImage ViewportWidget::renderMaterialIcon(int size, QString* renderer) {
    return m_window ? m_window->renderMaterialIcon(size, renderer) : QImage();
}

QStringList ViewportWidget::materialNamesIn(const QString& path, QString* error) const {
    return VulkanWindow::materialNamesIn(path, error);
}

bool ViewportWidget::applyMaterialFile(const QString& path, QString* error, int* missingMaps, int* relocatedMaps, const QString& material,
                                       QStringList* notes) {
    if (m_window) {
        return m_window->applyMaterialFile(path, error, missingMaps, relocatedMaps, material, notes);
    }
    if (error != nullptr) {
        *error = tr("The viewport is not available.");
    }
    return false;
}

std::shared_ptr<RenderSceneHolder> ViewportWidget::captureRenderScene() {
    return m_window ? m_window->captureRenderScene() : nullptr;
}

bool ViewportWidget::setMaterialOverlays(const std::vector<MaterialOverlay>& overlays) {
    return m_window && m_window->setMaterialOverlays(overlays);
}

std::shared_ptr<const OverlayImage> ViewportWidget::overlayImage(const QString& path, OverlayImageKind kind) {
    return m_window ? m_window->overlayImage(path, kind) : nullptr;
}

void ViewportWidget::setJointTransformDial(int dial, double value, bool absolute) {
    withWindow([dial, value, absolute](VulkanWindow& w) { w.setJointTransformDial(dial, value, absolute); });
}

void ViewportWidget::endJointTransformEdit() {
    withWindow([](VulkanWindow& w) { w.endJointTransformEdit(); });
}

void ViewportWidget::toggleJointModal(int kind) {
    withWindow([kind](VulkanWindow& w) { w.toggleJointModal(kind); });
}

void ViewportWidget::setShowSkeleton(bool on) {
    // The window de-duplicates the state itself; only a real change is announced, so the
    // strip ↔ View-menu sync (both driven by the signal) stays one round-trip.
    if (!m_window || m_window->showSkeleton() == on) {
        return;
    }
    m_window->setShowSkeleton(on);
    emit skeletonVisibilityChanged(on);
}

bool ViewportWidget::showSkeleton() const {
    return m_window && m_window->showSkeleton();
}

void ViewportWidget::resetView() {
    withWindow([](VulkanWindow& w) { w.resetView(); });
}

void ViewportWidget::selectView(ViewPreset view, int camera) {
    withWindow([view, camera](VulkanWindow& w) { w.selectView(view, camera); });
}

ViewChoice ViewportWidget::currentView() const {
    return m_window ? m_window->currentView() : ViewChoice();
}

void ViewportWidget::setAxisView(AxisView view) {
    withWindow([view](VulkanWindow& w) { w.setAxisView(view); });
}

void ViewportWidget::flipView() {
    withWindow([](VulkanWindow& w) { w.flipView(); });
}

void ViewportWidget::frameSelected() {
    withWindow([](VulkanWindow& w) { w.frameSelected(); });
}

void ViewportWidget::groundFigure() {
    withWindow([](VulkanWindow& w) { w.groundFigure(); });
}

void ViewportWidget::applySoftBodySettings() {
    withWindow([](VulkanWindow& w) { w.applySoftBodySettings(); });
}

// (The page's default for the joint highlight is the engine's, in percent.)
static_assert(SelectionSettings::kDefaultJointOpacity == static_cast<double>(kJointHighlightDefaultOpacity) * 100.0,
              "Preferences -> Selection: the joint highlight's default opacity is the viewport's");

void ViewportWidget::setSelectionOutline(const QColor& color, double opacity) {
    withWindow([&](VulkanWindow& w) { w.setSelectionOutline(color, static_cast<float>(opacity)); });
}

void ViewportWidget::setJointHighlight(const QColor& color, double opacity) {
    withWindow([&](VulkanWindow& w) { w.setJointHighlight(color, static_cast<float>(opacity)); });
}

static_assert(SelectionSettings::kDefaultHoverOpacity == static_cast<double>(kJointHoverDefaultOpacity) * 100.0,
              "Preferences -> Selection: the hover highlight's default opacity is the viewport's");

void ViewportWidget::setJointHover(const QColor& color, double opacity) {
    withWindow([&](VulkanWindow& w) { w.setJointHover(color, static_cast<float>(opacity)); });
}

void ViewportWidget::setEnvironment(const QString& hdrPath) {
    withWindow([&](VulkanWindow& w) { w.setEnvironmentFile(hdrPath); });
}

void ViewportWidget::setLightingSettings(const LightingSettings& settings) {
    withWindow([&](VulkanWindow& w) { w.setLightingSettings(settings); });
}

void ViewportWidget::undo() {
    withWindow([](VulkanWindow& w) { w.undo(); });
}

void ViewportWidget::redo() {
    withWindow([](VulkanWindow& w) { w.redo(); });
}

void ViewportWidget::registerLightingUndo(const LightingSettings& preEdit, const QString& preEditBackdrop) {
    withWindow([&](VulkanWindow& w) { w.registerLightingUndo(preEdit, preEditBackdrop); });
}

void ViewportWidget::setBackdropImage(const QString& path) {
    withWindow([&](VulkanWindow& w) { w.setBackdropImage(path); });
}

QString ViewportWidget::backdropImage() const {
    return m_window ? m_window->backdropImage() : QString();
}

ToonSettings ViewportWidget::toonSettings() const {
    return m_window ? m_window->toonSettings() : ToonSettings();
}

void ViewportWidget::setToonSettings(const ToonSettings& settings) {
    withWindow([&](VulkanWindow& w) { w.setToonSettings(settings); });
}

void ViewportWidget::registerToonUndo(const ToonSettings& preEdit) {
    withWindow([&](VulkanWindow& w) { w.registerToonUndo(preEdit); });
}

PostSettings ViewportWidget::postSettings() const {
    return m_window ? m_window->postSettings() : PostSettings();
}

void ViewportWidget::setPostSettings(const PostSettings& settings) {
    withWindow([&](VulkanWindow& w) { w.setPostSettings(settings); });
}

void ViewportWidget::registerPostUndo(const PostSettings& preEdit) {
    withWindow([&](VulkanWindow& w) { w.registerPostUndo(preEdit); });
}

bool ViewportWidget::renderCartoon(int width, int height, bool transparent, CartoonPicture& out, QString* error) {
    if (!m_window) {
        if (error != nullptr) {
            *error = tr("The viewport is not available.");
        }
        return false;
    }
    return m_window->renderCartoon(width, height, transparent, out, error);
}

int ViewportWidget::cartoonMapsForRender(bool start) {
    return m_window ? m_window->cartoonMapsForRender(start) : 0;
}

QSize ViewportWidget::viewportPixelSize() const {
    return m_window ? m_window->pixelExtent() : QSize();
}

std::uint64_t ViewportWidget::renderStamp(bool cartoon) {
    return m_window ? m_window->renderStamp(cartoon) : 0;
}

bool ViewportWidget::setVrMode(bool on) {
    return m_window && m_window->setVrMode(on);
}

bool ViewportWidget::vrModeActive() const {
    return m_window && m_window->vrModeActive();
}

void ViewportWidget::recenterVr() {
    withWindow([](VulkanWindow& w) { w.recenterVr(); });
}

void ViewportWidget::createStrip() {
    m_strip = new ViewportStrip(this);

    // Strip -> window, always through the facade methods so the menus, the keys and the strip
    // take one path (and the skeleton toggle announces itself once, via the signal below).
    connect(m_strip, &ViewportStrip::shadeModeSelected, this, &ViewportWidget::setShadeMode);
    connect(m_strip, &ViewportStrip::viewSelected, this, &ViewportWidget::selectView);
    connect(m_strip, &ViewportStrip::homeClicked, this, &ViewportWidget::resetView);
    connect(m_strip, &ViewportStrip::groundClicked, this, &ViewportWidget::groundFigure);
    connect(m_strip, &ViewportStrip::skeletonToggled, this, &ViewportWidget::setShowSkeleton);

    // Window -> strip: the view caption follows the camera (keys, View menu, orbit), the shader
    // picker follows the shade mode, the badge follows the joint mouse mode, and the Skeleton
    // button follows the overlay state whoever changed it (the signal is the single source of truth).
    connect(m_window, &VulkanWindow::viewChanged, m_strip, &ViewportStrip::setView);
    // ... and the View picker lists the scene's cameras, by their names (one entry each).
    const auto listCameras = [this]() {
        QStringList names;
        for (const SceneCamera& camera : m_window->cameras()) {
            names.push_back(QString::fromStdString(camera.name));
        }
        m_strip->setCameraNames(names);
        const ViewChoice view = m_window->currentView();
        m_strip->setView(view.view, view.camera);
    };
    connect(m_window, &VulkanWindow::camerasChanged, m_strip, listCameras);
    connect(m_window, &VulkanWindow::shadeModeChanged, m_strip, &ViewportStrip::setShadeMode);
    connect(m_window, &VulkanWindow::jointModalChanged, m_strip, &ViewportStrip::setJointModeBadge);
    // The Rendered mode: what it is doing under the strip's Render button; why it could not start.
    connect(m_window, &VulkanWindow::tracedStatusChanged, m_strip, &ViewportStrip::setRenderStatus);
    // The Cartoon Shaded mode: its cartoon maps in the making, on the same line (the strip gives
    // each mode a slot of its own: neither wipes the other's word).
    connect(m_window, &VulkanWindow::toonStatusChanged, m_strip, &ViewportStrip::setCartoonStatus);
    connect(m_window, &VulkanWindow::hairShadeStatusChanged, m_strip, &ViewportStrip::setHairStatus);
    connect(m_window, &VulkanWindow::tracedModeFailed, this, [this](const QString& message) {
        if (m_window && m_window->scriptRunning()) {
            qInfo().noquote() << "[traced] the Rendered mode is not available:" << message;
            return; // (a scripted run waits for no dialog)
        }
        // From the event loop, not from here: the signal arrives out of the middle of a frame (or
        // the engine's poll tick, or the renderer's initialisation), and a modal box must not
        // nest its event loop inside one.
        QMetaObject::invokeMethod(
            this, [this, message] { QMessageBox::information(window(), tr("Rendered Mode"), message); }, Qt::QueuedConnection);
    });
    connect(m_window, &VulkanWindow::vrModeChanged, m_strip, &ViewportStrip::setVrActive);
    connect(m_strip, &ViewportStrip::vrModeToggled, this, &ViewportWidget::vrModeRequested);
    // The strip's Selection button: the Preferences dialog on its Selection page (the shell opens it).
    connect(m_strip, &ViewportStrip::selectionSettingsClicked, this,
            [this]() { emit preferencesRequested(tr("Selection")); });
    // The strip's Render button: Render -> Render Image, as F12 (the shell opens the window).
    connect(m_strip, &ViewportStrip::renderClicked, this, [this]() { emit renderWindowRequested(renderwindowrequest::kRender); });
    m_strip->setVrActive(m_window->vrModeActive());
    connect(this, &ViewportWidget::skeletonVisibilityChanged, m_strip,
            &ViewportStrip::setSkeletonChecked);
    listCameras();
    m_strip->setSkeletonChecked(m_window->showSkeleton());
}

void ViewportWidget::anchorStrip() {
    if (m_strip && m_container) {
        m_strip->anchorTo(m_container);
    }
}

void ViewportWidget::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!m_strip) {
        return;
    }
    m_strip->show();
    m_strip->raise();
    anchorStrip();
}

void ViewportWidget::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    if (m_strip) {
        m_strip->hide();
    }
}

void ViewportWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    anchorStrip();
}

void ViewportWidget::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    anchorStrip();
}

bool ViewportWidget::eventFilter(QObject* watched, QEvent* event) {
    // (A scripted test drives the keys itself and runs on a desktop in use: a REAL key that
    // reaches its window is not part of it. This filter runs before the viewport's own event(),
    // which shields the gestures: without the same test here a real Esc deselected mid-script.)
    const bool realKeyUnderScript = event->type() == QEvent::KeyPress && m_window && m_window->scriptRunning() &&
                                    event->spontaneous();
    // ESCAPE, anywhere in the application, leaves VR Mode (installed on the application for
    // that; the event is read at the WINDOW it arrives at, once per press). Not while the joint
    // mouse mode is on — its Esc puts the joint back, and JointModalInput consumes it — and not
    // while a modal dialog has the keyboard (its own Esc closes it).
    if (event->type() == QEvent::KeyPress && !realKeyUnderScript && watched->isWindowType() && m_window && m_window->vrModeActive() &&
        m_window->jointModal() < 0 && QApplication::activeModalWidget() == nullptr) {
        const auto* key = static_cast<const QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape && !key->isAutoRepeat()) {
            m_window->setVrMode(false);
            return true;
        }
    }
    // ESCAPE with nothing else claiming it — no joint mouse mode, no VR Mode, no text field being
    // edited (its own Esc cancels the edit) — DESELECTS whatever the scene has selected: a
    // light, or the model and its joint. Read at the main window and the viewport's own window only, so the
    // manual's Esc (its own top-level window) still closes it; a modal dialog never lets a key
    // reach either (the scripted import's progress dialog lingers as the "active modal widget"
    // without the keyboard, which is why that test is not made here).
    if (event->type() == QEvent::KeyPress && !realKeyUnderScript && m_window && m_window->jointModal() < 0 &&
        !m_window->vrModeActive() && (watched == m_window || watched == window()->windowHandle())) {
        const auto* key = static_cast<const QKeyEvent*>(event);
        // An edit in progress keeps its Esc: a scrub field's inline editor (a QLineEdit under a
        // DragNumberBox), an item view's inline RENAME editor (the Asset Manager's collections: a
        // QLineEdit inside the tree, whose Esc cancels the rename), a spin box, a text edit — not
        // the Asset Manager's search field, which merely holds the focus until the viewport is clicked.
        QWidget*   focus = QApplication::focusWidget();
        const auto inItemView = [](QWidget* w) {
            for (QWidget* p = w != nullptr ? w->parentWidget() : nullptr; p != nullptr; p = p->parentWidget()) {
                if (qobject_cast<QAbstractItemView*>(p) != nullptr) {
                    return true;
                }
            }
            return false;
        };
        // (… and any line edit that says it is an inline editor: the dynamic property `inlineEdit`
        // — an overlay card's rename.)
        const bool editing = (qobject_cast<QLineEdit*>(focus) != nullptr && focus->parentWidget() != nullptr &&
                              (qobject_cast<DragNumberBox*>(focus->parentWidget()) != nullptr || inItemView(focus) ||
                               focus->property("inlineEdit").toBool())) ||
                             qobject_cast<QAbstractSpinBox*>(focus) != nullptr || qobject_cast<QTextEdit*>(focus) != nullptr;
        if (key->key() == Qt::Key_Escape && !key->isAutoRepeat() && !editing && m_window->hasSelection()) {
            m_window->clearSelection();
            return true;
        }
    }
    // THE STRIP FOLLOWS THE MAIN WINDOW (the type first: this filter sees every event in the process).
    const QEvent::Type t = event->type();
    if ((t == QEvent::Move || t == QEvent::Resize || t == QEvent::WindowStateChange || t == QEvent::WindowActivate) &&
        watched == window()) {
        if (t != QEvent::WindowActivate) {
            anchorStrip();
        } else {
            // The main window was activated (focus, un-minimize, user click): re-raise the strip
            // so it can't sit BEHIND the main window. On X11 a top-level strip's stacking
            // relative to its owner is the WM's call, so we re-assert it whenever the owner is
            // raised. WindowActivate, not ActivationChange (which is also sent on deactivation):
            // the strip must not be raised over a modal dialog or the splash while they hold the
            // focus.
            if (m_strip && m_strip->isVisible()) {
                m_strip->raise();
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

ViewportWidget::~ViewportWidget() {
    if (QCoreApplication::instance()) {
        QCoreApplication::instance()->removeEventFilter(this); // (eventFilter: Esc, and the strip's anchoring)
    }
    // The QVulkanInstance (m_instance) owns the VkInstance, and the VulkanWindow's
    // device/renderer were created from it. Qt would otherwise destroy the window via the
    // base QWidget destructor — i.e. AFTER m_instance is gone — leaving the renderer to
    // call vkDestroyDevice on a dead instance. Destroy the container (hence the window,
    // hence all Vulkan objects) here, explicitly, while m_instance is still alive.
    //
    // The container goes BEFORE the strip: the window's teardown (releaseVulkan) ends an open
    // joint mouse mode by emitting jointModalChanged(-1), which lands on the strip's badge — with
    // the strip already deleted that was a use-after-free. The strip is also unhooked first so
    // that emit can't re-anchor it against a container mid-destruction.
    if (m_window && m_strip) {
        disconnect(m_window, nullptr, m_strip, nullptr);
    }
    // The joint mouse mode's application-wide input goes first too, unhooked from the window: it
    // holds the window's pointer, and the same teardown emit would reach it through this widget.
    if (m_window) {
        disconnect(m_window, nullptr, this, nullptr);
    }
    delete m_modalInput;
    m_modalInput = nullptr;
    delete m_container;
    m_container = nullptr;
    m_window = nullptr; // was owned by m_container; now dangling — clear it

    // The strip is an owned top-level window with no Vulkan resources (Qt would also delete it
    // as a child, but explicit keeps every pointer here accounted for).
    delete m_strip;
    m_strip = nullptr;
}

} // namespace pose
