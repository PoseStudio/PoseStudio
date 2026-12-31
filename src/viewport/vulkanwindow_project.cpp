// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_project.cpp
 * @brief VulkanWindow's side of the DOCUMENT: File → New's scene reset, the `.pss` project file
 *        saved and opened (scene/projectfile.h), and the document's identity (path + unsaved flag).
 *
 * One of the translation units of VulkanWindow — see vulkanwindow.h for the map. A project file
 * REFERENCES every model by its import path and stores numbers: so saving is a capture of the
 * live scene into a ProjectDocument, and opening is parse → link pre-flight → resetToEmptyScene →
 * re-import each source and restore its transform, pose, pins and material edits → the
 * environment, the light objects, the camera and the shade mode the scene was saved in. Nothing
 * of the scene is touched until the whole document has parsed and every source has been found
 * (or skipped by the caller).
 *
 * The reader and writer of the file itself are Qt-free (scene/projectfile.{h,cpp}); the shell's
 * dialogs — the unsaved-changes prompt, the missing-file recovery — are MenuManager's.
 */

#include "vulkanwindow.h"

#include "importformats.h"
#include "librarypaths.h"
#include "perflog.h" // a project's save and open, timed for the session's log
#include "rendering/vulkancommon.h" // VulkanError
#include "rendering/vulkanrenderer.h"
#include "scene/armature.h"
#include "scene/environment.h" // the procedural studio, put back when no panorama is to light the scene
#include "scene/model.h"
#include "scene/scene.h"

#include <QDebug>
#include <QFileInfo>
#include <QTimer>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

// decompose() lives in the experimental gtx set — this TU opts in (it only feeds the .pss
// save path, so the flag's blast radius is one translation unit).
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/matrix_decompose.hpp>

#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace pose {

void VulkanWindow::resetToEmptyScene() {
    resetScene(QString()); // (lit by the default environment)
}

void VulkanWindow::resetScene(const QString& environment) {
    if (!m_renderer) {
        return; // no renderer yet: a fresh launch already IS the empty scene
    }
    // 1. Close open pose edits FIRST — a settle or a fall would otherwise keep ticking past
    //    the reset and retarget at already-deleted models (the deleteModel bug).
    closeOpenPoseEdits();
    m_lightDrag = LightDrag{}; // (a marker's drag does not outlive the lights it indexed)
    m_pinDrag = PinPointDrag{}; // (nor a joined pin's marker the figure it was on)
    m_softTail.figures.clear(); // (nor the soft tail the figures it ticked)
    m_softTail.timer->stop();
    // 2. Every model + selection + active figure (the device-wait guard lives in the renderer,
    //    as for deleteModel).
    m_renderer->clearModels();
    // 3. The views → Perspective, every view at its default framing (the new scene is looked at
    //    as a fresh launch looks at it); the scene cameras go with the deferred state below.
    endCameraEdit();
    m_cameraEdit = false;
    m_preEditCameras.clear();
    m_view = ViewChoice{};
    m_cameraPivotOf = -1;
    for (int slot = 0; slot < kViewSlotCount; ++slot) {
        m_viewFramings[static_cast<std::size_t>(slot)] = defaultViewFraming(static_cast<ViewPreset>(slot));
    }
    // 4. Deferred state → startup defaults: shade mode, skeleton, lighting dials, the cartoon
    //    settings, the light objects, the environment path, the import queue and the pending
    //    pose all drop.
    const bool skeletonWasShown = m_deferred.showSkeleton;
    m_deferred = DeferredSceneState{};
    // 5. THE ENVIRONMENT, decided once: the panorama the caller names (a project's own), else
    //    the default panorama, else the procedural studio.
    //    - Nothing asked for BEFORE the reset may land after it: the request id moves on first
    //      (a panorama still baking for the scene that is gone used to land on the new one
    //      wherever the reset itself started no bake).
    //    - A panorama that already lights the scene stays as it is (no bake at all).
    //    - Any other is baked off-thread, with autoAimKey=false so the AUTHORED default dials
    //      win over a key light aimed at whatever environment was up before (design D2).
    //    - With NO panorama to use — a copy whose libraries hold none — the procedural studio is
    //      put BACK: the scene used to stay lit, and rendered, by the previous project's
    //      panorama, while the Environment tab and the saved file said "none".
    QString startup = environment;
    if (startup.isEmpty() || !QFileInfo::exists(startup)) {
        startup = defaultEnvironmentPath();
    }
    ++m_environmentRequestId;
    if (startup.isEmpty() || !QFileInfo::exists(startup)) {
        startup.clear();
        if (!m_appliedEnvironmentPath.isEmpty()) {
            try {
                m_renderer->applyBakedEnvironment(bakeEnvironment(generateStudioEnvironment())); // (as the Scene's constructor)
            } catch (const VulkanError& e) {
                failDevice("Environment upload", e); // (the upload allocates GPU objects, like a bake's)
                return;
            }
            m_appliedEnvironmentPath.clear();
            m_appliedEnvironmentScale = 1.0f;
            m_appliedEnvironmentCleaned.reset();
        }
    } else if (startup != m_appliedEnvironmentPath) {
        beginEnvironmentBake(startup, /*autoAimKey=*/false);
    }
    // 6. Push the deferred defaults into the scene (shade mode / skeleton / lighting dials /
    //    cartoon settings / an empty list of lights) — and no image backdrop.
    m_deferred.applyTo(*m_renderer);
    syncBackdropImage();
    ++m_camerasRevision; // (no scene camera is left: the Properties tab is told by the frame's notify)
    m_outlineCamera = -1; // (nor a row of the Scene panel: one first collection, empty)
    ++m_outlineRevision;
    applyView();         // Perspective at its default, through the viewport's own lens
    announceView();
    //    … and say so where the shade mode was another (the strip's picker mirrors the signal;
    //    the Rendered mode's engine stops with its row).
    if (m_announcedShadeMode != m_deferred.shadeMode) {
        m_announcedShadeMode = m_deferred.shadeMode;
        emit shadeModeChanged(m_deferred.shadeMode);
    }
    //    … and likewise for the skeleton overlay (the View menu's entry and the strip's button
    //    mirror it: after an Open they went on showing it as on, with the overlay gone).
    if (skeletonWasShown != m_deferred.showSkeleton) {
        emit showSkeletonChanged(m_deferred.showSkeleton);
    }
    //    … and the cartoon renderer's settings, back at their defaults: the Cartoon tab follows.
    emit toonRestored(m_deferred.toon);
    //    … and the post processing likewise (applyView, above, pushed the look made of it).
    emit postRestored(m_deferred.post);
    //    … and the Environment tab: its dials and its HDRI caption. Said HERE, so every caller —
    //    File → New, the scripted `new`, a project opened — leaves the tab in step (it used to be
    //    the shell's job, and a reset that did not come through the shell left the tab on the
    //    previous scene's dials, which its next scrub then pushed over the new scene's).
    emit lightingRestored(m_deferred.lighting);
    emit environmentRestored(startup);
    emit backdropImageRestored(QString());
    syncTracedMode();
    // 7. History cleared LAST — nothing inside New registers an entry (the pre-edit bracket is
    //    closed at step 1), and Ctrl+Z must not undo a New.
    m_undoStack.clear();
    m_redoStack.clear();
    // 8. Document identity: a new scene has no .pss path and nothing unsaved — Save must offer
    //    Save As (not silently overwrite the file that was open before), and the close prompt
    //    stays quiet. Last, so the camera reset above can't re-dirty it.
    setProjectPath(QString());
    setProjectClean();
    requestUpdate();
}

std::vector<ProjectMaterial> VulkanWindow::captureMaterialEdits(const Model& model) {
    // The zones whose material differs from the imported one — the values and the texture slots
    // that were replaced or cleared.
    std::vector<ProjectMaterial> out;
    for (const Model::MaterialOverride& o : model.materialOverrides()) {
        ProjectMaterial pm;
        pm.zone = o.zone;
        pm.params = o.params;
        pm.whole = true;                // (every value is the zone's as it stands: ProjectMaterial::whole)
        pm.occurrence = o.occurrence;   // (… and which of the zones with its name it is)
        for (const auto& [slot, source] : o.textures) {
            pm.textures.push_back({slot, source});
        }
        out.push_back(std::move(pm));
    }
    return out;
}

ProjectFigure VulkanWindow::captureProjectFigure(const Model& figure) const {
    const Model* model = &figure;
    ProjectFigure fig;
    fig.source = model->sourcePath();
    fig.name = model->displayName(); // the Scene panel: its name, its collection and place, its two switches
    fig.outline = model->outlineSlot();
    fig.outlined = model->outlinePlaced();
    fig.attachments = captureAttachments(*model); // (the hair fitted onto her: fitted onto her again)
    {

        // Split the snapshot rows: rotations -> pose, @trans: -> root translation, @pin: -> pins.
        // (The joined pins are read off the armature, pair by pair: a snapshot row holds both
        // names in one text.)
        glm::vec3 rootTranslation(0.0f);
        std::string rootBone;
        const Armature&   arm = model->armature();
        const std::size_t boneCount = arm.boneCount();
        for (const Armature::JoinedPin& pin : model->joinedPins()) {
            if (pin.a < 0 || pin.b < 0 || static_cast<std::size_t>(pin.a) >= boneCount || static_cast<std::size_t>(pin.b) >= boneCount) {
                continue;
            }
            ProjectJoinedPin saved;
            saved.a = arm.boneName(static_cast<std::size_t>(pin.a));
            saved.b = arm.boneName(static_cast<std::size_t>(pin.b));
            // (A pin point still at its joint is not written: "" = at the joint.)
            if (!pin.atJoint(0) && pin.pointA.bone >= 0 && static_cast<std::size_t>(pin.pointA.bone) < boneCount) {
                saved.pointBoneA = arm.boneName(static_cast<std::size_t>(pin.pointA.bone));
                saved.pointOffsetA = pin.pointA.offset;
            }
            if (!pin.atJoint(1) && pin.pointB.bone >= 0 && static_cast<std::size_t>(pin.pointB.bone) < boneCount) {
                saved.pointBoneB = arm.boneName(static_cast<std::size_t>(pin.pointB.bone));
                saved.pointOffsetB = pin.pointB.offset;
            }
            fig.joinedPins.push_back(std::move(saved));
        }
        for (const auto& [name, value] : model->capturePose()) {
            if (name.compare(0, sizeof(kPoseJoinPrefix) - 1, kPoseJoinPrefix) == 0 ||
                name.compare(0, sizeof(kPoseJoinPoint1Prefix) - 1, kPoseJoinPoint1Prefix) == 0 ||
                name.compare(0, sizeof(kPoseJoinPoint2Prefix) - 1, kPoseJoinPoint2Prefix) == 0) {
                continue;
            }
            if (name.compare(0, sizeof(kPosePinPrefix) - 1, kPosePinPrefix) == 0) {
                fig.pins.push_back(name.substr(sizeof(kPosePinPrefix) - 1));
            } else if (name.compare(0, sizeof(kPoseTranslationPrefix) - 1,
                           kPoseTranslationPrefix) == 0) {
                rootBone = name.substr(sizeof(kPoseTranslationPrefix) - 1);
                rootTranslation = value;
            } else {
                fig.pose.emplace_back(name, value);
            }
        }
        if (!rootBone.empty()) {
            fig.rootBone = std::move(rootBone);
            fig.rootTranslation = rootTranslation;
        }
        // The Materials tab's edits.
        fig.materials = captureMaterialEdits(*model);

        // Decompose the model matrix into TRS (the document stores it channel-wise).
        glm::quat rotation;
        glm::vec3 skew;
        glm::vec4 perspective;
        if (glm::decompose(model->transform(), fig.scale, rotation, fig.translation, skew, perspective)) {
            fig.rotation = glm::vec4(rotation.x, rotation.y, rotation.z, rotation.w);
        }
    }
    return fig;
}

bool VulkanWindow::captureProjectDocument(ProjectDocument& out) const {
    if (!m_renderer) {
        return false;
    }
    out = ProjectDocument{};
    out.collections = m_deferred.collections; // the Scene panel's collections

    Scene& scn = scene();
    for (std::size_t i = 0; i < scn.modelCount(); ++i) {
        const Model* model = scn.modelAt(i);
        // (A piece ATTACHED to a figure is written with her: captureProjectFigure's attachments.)
        if (!model || model->isAttached()) {
            continue;
        }
        out.figures.push_back(captureProjectFigure(*model));
    }

    out.environment.hdri = m_deferred.environmentPath.toStdString();
    out.environment.backdropImage = m_deferred.backdropImagePath.toStdString(); // ("" = none: not written)
    out.environment.settings = m_deferred.lighting;
    out.lights = m_deferred.lights;
    out.toon = m_deferred.toon;
    out.post = m_deferred.post;

    const Camera& cam = m_renderer->camera();
    out.camera.target = cam.target();
    out.camera.yaw = cam.yaw();
    out.camera.pitch = cam.pitch();
    out.camera.distance = cam.distance();
    out.camera.ortho = cam.orthographic();

    // THE SCENE CAMERAS and THE VIEWS: which view is looked through, and where each view that
    // keeps a framing stands (the current one's off the renderer's camera, where it lives while
    // it is shown).
    out.cameras = m_deferred.cameras;
    out.views.present = true;
    out.views.camera = viewCamera();
    out.views.current = out.views.camera >= 0 ? std::string("camera") : std::string(kViewKeys[std::max(viewSlot(m_view.view), 0)]);
    for (int slot = 0; slot < kViewSlotCount; ++slot) {
        const Camera::Framing framing = slot == viewSlot(m_view.view) ? cam.framing() : m_viewFramings[static_cast<std::size_t>(slot)];
        ProjectViewFraming&   saved = out.views.framings[static_cast<std::size_t>(slot)];
        saved.present = true;
        saved.target = framing.target;
        saved.yaw = framing.yaw;
        saved.pitch = framing.pitch;
        saved.distance = framing.distance;
        saved.roll = framing.roll;
    }

    // THE VIEW: the shade mode the viewport is in, by its picker row's name (ProjectView) — a
    // scene set up as a cartoon is opened as a cartoon.
    out.view.shadeMode = projectShadeModeName(m_deferred.shadeMode);
    return true;
}

bool VulkanWindow::saveProjectFile(const QString& path, QString* reason) {
    PerfLog::Scope timed("project.save");
    if (reason != nullptr) {
        reason->clear();
    }
    landAnimatedEdits(); // the pose at rest, not a transient mid-settle / mid-fall frame — and no gesture ended (as savePose)
    syncOutlineModels(); // (a model no frame has shown yet has its name and place in the Scene panel all the same)
    ProjectDocument doc;
    if (!captureProjectDocument(doc)) {
        return false;
    }
    std::string why;
    const bool  written = writeProjectFile(path.toStdString(), doc, &why);
    if (reason != nullptr) {
        *reason = QString::fromStdString(why);
    }
    return written;
}

bool VulkanWindow::restoreProjectFigure(int modelIndex, const ProjectFigure& fig, const char* what) {
    Model* model = (modelIndex >= 0 ? scene().modelAt(static_cast<std::size_t>(modelIndex)) : nullptr);
    if (model == nullptr) {
        return true; // (nothing to restore onto)
    }
    // Rebuild the saved TRS (translation · quaternion rotation · scale) and restore the pose
    // (rotations + root translation + pins).
    const glm::mat4 transform = glm::translate(glm::mat4(1.0f), fig.translation)
                            * glm::mat4_cast(glm::quat(fig.rotation.w, fig.rotation.x, fig.rotation.y,
                                              fig.rotation.z))
                            * glm::scale(glm::mat4(1.0f), fig.scale);
    model->setTransform(transform);

    PoseSnapshot rows;
    for (const auto& [name, value] : fig.pose) {
        rows.emplace_back(name, value);
    }
    if (!fig.rootBone.empty()) {
        rows.emplace_back(std::string(kPoseTranslationPrefix) + fig.rootBone, fig.rootTranslation);
    }
    for (const std::string& pin : fig.pins) {
        rows.emplace_back(std::string(kPosePinPrefix) + pin, glm::vec3(1.0f, 0.0f, 0.0f));
    }
    for (const ProjectJoinedPin& pin : fig.joinedPins) {
        const std::string joints = pin.a + kPoseJoinSeparator + pin.b;
        rows.emplace_back(std::string(kPoseJoinPrefix) + joints, glm::vec3(1.0f, 0.0f, 0.0f));
        // (A moved pin point: the snapshot's own row for it — "@join1:" the first joint's end.)
        if (!pin.pointBoneA.empty()) {
            rows.emplace_back(std::string(kPoseJoinPoint1Prefix) + joints + kPoseJoinSeparator + pin.pointBoneA, pin.pointOffsetA);
        }
        if (!pin.pointBoneB.empty()) {
            rows.emplace_back(std::string(kPoseJoinPoint2Prefix) + joints + kPoseJoinSeparator + pin.pointBoneB, pin.pointOffsetB);
        }
    }
    model->applyPose(rows);
    return restoreProjectMaterials(modelIndex, fig.materials, what);
}

bool VulkanWindow::restoreProjectMaterials(int modelIndex, const std::vector<ProjectMaterial>& materials, const char* what) {
    Model* model = (modelIndex >= 0 ? scene().modelAt(static_cast<std::size_t>(modelIndex)) : nullptr);
    if (model == nullptr || materials.empty()) {
        return true; // (nothing to restore onto, or nothing to restore)
    }
    // The saved material edits, by zone key (a zone the re-imported file no longer has is
    // left out, as an unknown pose row would be). They create textures and vertex buffers on
    // the GUI thread, whose VK_CHECKs can throw from inside this menu action — where an
    // exception that escapes ends the application: the one device-loss path instead
    // (failDevice releases the renderer, and everything of the scene with it).
    try {
        std::vector<std::pair<int, std::vector<MaterialOverlay>>> overlayStacks;
        OverlayBake slotBake; // (one for the model: the zones of one map are handed the same derived image)
        for (const ProjectMaterial& m : materials) {
            // (A capture in memory — a hair taken off and fitted again by undo — holds every value
            // whole, and says which of the zones with its name it is; a file's holds the values it
            // names, for every zone with the name: ProjectMaterial::whole and ::occurrence.)
            const std::vector<std::size_t> meshes = model->zoneMeshes(m.zone, m.occurrence);
            model->applyMaterialOverride(m.zone, m.params, m.whole ? nullptr : &m.named, m.occurrence);
            // … its overlays, painted once every slot below is in place (an overlay image that
            // is gone is left out of the composite, with a warning in the log; the stack keeps it).
            if (!m.params.overlays.empty()) {
                for (const std::size_t i : meshes) {
                    overlayStacks.emplace_back(static_cast<int>(i), m.params.overlays);
                }
            }
            // … and its texture slots: a replaced map decoded from its file (a file that is gone
            // leaves the import's own, with a warning in the log), a cleared one cleared. ALL OF
            // A ZONE'S SLOTS AS ONE BATCH (applySlotSources): bound one at a time, each slot of a
            // packed binding — the parameter map's four, the layer map's four, the base color
            // and its cutout — packed and uploaded that map again with the partners it found, so
            // a zone saved with a library material's maps cost about ten upload round trips at
            // every Open where three or four make the same textures.
            std::vector<std::pair<MaterialMap, std::string>> zoneSlots; // (not "slots": that word is Qt's)
            for (const ProjectTexture& t : m.textures) {
                MaterialMap map = MaterialMap::BaseColor;
                if (materialMapByName(t.slot, map)) {
                    zoneSlots.emplace_back(map, t.source);
                }
            }
            if (!zoneSlots.empty()) {
                for (const std::size_t i : meshes) {
                    applySlotSources(modelIndex, static_cast<int>(i), zoneSlots, slotBake);
                }
            }
        }
        setModelOverlays(modelIndex, overlayStacks);
        scene().syncSmoothing(modelIndex); // (a zone whose saved smoothing is not the import's: its geometry follows)
    } catch (const VulkanError& e) {
        failDevice(what, e);
        return false;
    }
    return true;
}

int VulkanWindow::loadProjectFile(const QString& path,
                                  const std::map<std::string, std::string>& recovered,
                                  std::vector<std::string>& missing, std::string& error) {
    PerfLog::Scope timed("project.open", 0.0);
    if (!m_renderer) {
        // (For the log: a caller that can wait for the renderer asks rendererReady() first, as
        // the startup open of a project does.)
        error = "no renderer yet";
        return -1;
    }
    if (dragInFlight()) {
        error = tr("A drag is in flight: release the mouse first.").toStdString();
        return -1;
    }

    // 1. VALIDATE FIRST — the scene is untouched until the whole document has parsed.
    ProjectDocument doc;
    if (!readProjectFile(path.toStdString(), doc, error)) {
        return -1;
    }

    // 2. LINK RECOVERY PRE-FLIGHT — every figure's source must exist on disk (after applying the
    //    caller's re-pointed paths; a source the caller mapped to "" is SKIPPED: left out of the
    //    load, as the recovery dialog's Skip promises). Anything still missing is reported and the
    //    scene is left exactly as it was. The pieces ATTACHED to a figure (the hair fitted onto
    //    her) are asked for the same way: until 2026-12-19 a hair whose file had moved was left
    //    out with a line in the log alone, and the next Save wrote the project without it.
    auto resolveSource = [&recovered](const std::string& source) -> std::string {
        const auto it = recovered.find(source);
        return it != recovered.end() ? it->second : source;
    };
    auto resolve = [&resolveSource](const ProjectFigure& fig) -> std::string { return resolveSource(fig.source); };
    const auto askFor = [&missing](const std::string& source) {
        if (std::find(missing.begin(), missing.end(), source) == missing.end()) {
            missing.push_back(source);
        }
    };
    for (const ProjectFigure& fig : doc.figures) {
        const std::string src = resolve(fig);
        if (src.empty()) {
            continue; // (skipped: what she wore goes with her)
        }
        // (A MADE object — a primitive, a null — names no file: it is made again from its
        // source, primitives.h.)
        if (!isGeneratedSource(src) && !QFileInfo::exists(QString::fromStdString(src))) {
            askFor(fig.source);
        }
        for (const ProjectAttachment& piece : fig.attachments) {
            const std::string pieceSrc = resolveSource(piece.source);
            if (!pieceSrc.empty() && !QFileInfo::exists(QString::fromStdString(pieceSrc))) {
                askFor(piece.source);
            }
        }
    }
    if (!missing.empty()) {
        return 1;
    }

    // 3. RESET — a fresh scene to import into (New's body: models, camera home, deferred state,
    //    history cleared), lit by the DOCUMENT's panorama from the start: resolved here, before
    //    the reset, so one environment is baked — the reset used to start the default's bake on
    //    every core, and step 5 a second one that threw it away, at the busiest moment of an Open.
    //
    //    A panorama that is not where the project says is looked for BY NAME among the ones the
    //    HDRI menu lists: the stock set lay in the user's library up to 0.4.4 and ships in the
    //    built-in one since, and the application itself may have been moved.
    QString savedHdri = QString::fromStdString(doc.environment.hdri);
    if (!savedHdri.isEmpty() && !QFileInfo::exists(savedHdri)) {
        const QString found = LibraryPaths::hdriNamed(QFileInfo(savedHdri).fileName());
        if (!found.isEmpty()) {
            qInfo() << "[project] the saved panorama" << savedHdri << "is not there; using" << found;
            savedHdri = found;
        }
    }
    const bool hdriFound = !savedHdri.isEmpty() && QFileInfo::exists(savedHdri);
    if (!savedHdri.isEmpty() && !hdriFound) {
        qWarning() << "[project] the saved panorama is missing, keeping the default:" << savedHdri;
    }
    resetScene(hdriFound ? savedHdri : QString());
    if (!m_renderer) {
        error = tr("The graphics device failed while the scene was reset.").toStdString();
        return -1; // (the reset's own upload lost the device: failDevice has released everything)
    }
    // THE SCENE PANEL'S COLLECTIONS, before anything is filed in them (a project from before
    // the panel names none: the one first collection the reset left).
    if (!doc.collections.empty()) {
        m_deferred.collections = doc.collections;
        sanitizeCollections(m_deferred.collections);
    }

    // 4. IMPORT + RESTORE in document order (the order the user had them). A source whose import
    //    adds nothing — a file that can no longer be read (its own import has said why), or one
    //    with nothing to show, which the scene refuses — is SKIPPED, like a missing file the user
    //    chose to leave out: a warning in the log, and the load goes on. The other models, the
    //    environment, the lights and the camera do not depend on it; stopped there, as it used
    //    to be, the scene stood half-loaded under the previous view and lighting, with no frame
    //    requested.
    // (A figure's place among the models loaded, by its place in the document: a camera aimed at
    // a model names the document's place — SceneCamera::aimModel — and a figure left out moves
    // the ones after it up.)
    std::vector<int> loadedPlace;
    int              loaded = 0;
    for (const ProjectFigure& fig : doc.figures) {
        loadedPlace.push_back(-1);
        const std::string src = resolve(fig);
        if (src.empty()) {
            continue; // skipped in the recovery dialog
        }
        PendingImport import;
        import.path = QString::fromStdString(src);
        import.kind = importKindOf(import.path);
        // (… or an import that reports success without adding a model: nothing to restore onto.)
        const std::size_t modelsBefore = scene().modelCount();
        // (A made object is made again — vulkanwindow_create.cpp — and a file imported.)
        const bool made = isGeneratedSource(src) ? createFromSource(src) >= 0 : runImport(import, /*showProgress=*/true);
        Model*     model = made && scene().modelCount() > modelsBefore ? scene().modelAt(scene().modelCount() - 1) : nullptr;
        if (model == nullptr) {
            qWarning().noquote() << "[project] left out of the load, its import added nothing:" << import.path;
            continue;
        }
        const int figureIndex = static_cast<int>(scene().modelCount()) - 1;
        loadedPlace.back() = loaded++;
        if (!restoreProjectFigure(figureIndex, fig, "Project open")) {
            error = tr("The graphics device failed while the project's materials were restored. The 3D viewport is "
                       "unavailable until PoseStudio is restarted.")
                        .toStdString();
            return -1;
        }
        restoreOutlinePlace(figureIndex, fig.name, fig.outline, fig.outlined);
        // … and the pieces attached to her, fitted onto her again in order, each given its own
        // material edits (a piece skipped in the recovery dialog is left out; one that fails to
        // fit is left out too — she opens without it — with a line in the log; a figure of
        // another format wears none).
        for (const ProjectAttachment& piece : fig.attachments) {
            const std::string pieceSrc = resolveSource(piece.source);
            if (pieceSrc.empty()) {
                continue; // skipped in the recovery dialog
            }
            const QString file = QString::fromStdString(pieceSrc);
            QString       failure;
            const int     added = QFileInfo::exists(file) ? attachHairFile(figureIndex, file, /*showProgress=*/true, &failure) : -1;
            if (!m_renderer) {
                error = tr("The graphics device failed while the project's hair was fitted. The 3D viewport is "
                           "unavailable until PoseStudio is restarted.")
                            .toStdString();
                return -1;
            }
            if (added < 0) {
                qWarning().noquote() << "[project] the hair fitted onto" << import.path << "could not be fitted again; the figure"
                                     << "opens without it:" << file << (failure.isEmpty() ? QStringLiteral("(not there)") : "- " + failure);
                continue;
            }
            if (!restoreProjectMaterials(added, piece.materials, "Project open")) {
                error = tr("The graphics device failed while the project's materials were restored. The 3D viewport is "
                           "unavailable until PoseStudio is restarted.")
                            .toStdString();
                return -1;
            }
            restoreOutlinePlace(added, piece.name, piece.outline, piece.outlined);
        }
    }

    // 5. ENVIRONMENT — the saved dials; the panorama is the one the reset (step 3) put up, and
    //    is remembered here as the scene's own (a document that named none, or one nowhere to be
    //    found, keeps the default and remembers nothing). The Environment tab is told both ways:
    //    its dials through lightingRestored (the undo path's signal), its HDRI caption through
    //    environmentRestored — without either it kept showing the values from before the Open,
    //    and the next scrub pushed those over the loaded ones.
    m_deferred.lighting = doc.environment.settings;
    m_deferred.toon = doc.toon; // (the cartoon renderer's settings: applied with the dials below)
    m_deferred.post = clampedPostSettings(doc.post); // (the post processing: pushed with the look, when the view is applied below)
    // A color LUT that is no longer where the file says is looked for by its file name among
    // the LUTs the tab lists (both libraries); found nowhere, the scene opens without one.
    if (!m_deferred.post.lutPath.empty()) {
        const QString saved = QString::fromStdString(m_deferred.post.lutPath);
        if (!QFileInfo::exists(saved)) {
            const QString found = LibraryPaths::lutNamed(QFileInfo(saved).fileName());
            if (!found.isEmpty()) {
                qInfo() << "[project] the saved color LUT" << saved << "is not there; using" << found;
                m_deferred.post.lutPath = found.toStdString();
            } else {
                qWarning() << "[project] the saved color LUT is missing; the scene opens without one:" << saved;
                m_deferred.post.lutPath.clear();
            }
        }
    }
    if (hdriFound) {
        m_deferred.environmentPath = savedHdri;
    }
    //    THE IMAGE BACKDROP's picture: where the file says, else found again by its file name in
    //    the libraries' Backdrops folders (a library moved, a built-in picture that came with another
    //    install); found nowhere, the backdrop is turned OFF and the log says so — the scene is
    //    not shown in front of a flat grey that the file never meant. (Its dials are the
    //    lighting's, restored above; a project saved before there were image backdrops names
    //    none, and its mode is never Image.)
    //    (A file of the Image mode that names NO picture is the mode as the user left it — chosen,
    //    no picture yet: it opens so, since 2026-12-13, when the mode stopped taking a picture of
    //    its own.)
    QString backdropPicture = QString::fromStdString(doc.environment.backdropImage);
    bool    pictureLost = false;
    if (!backdropPicture.isEmpty() && !QFileInfo::exists(backdropPicture)) {
        const QString found = LibraryPaths::backdropNamed(QFileInfo(backdropPicture).fileName());
        if (!found.isEmpty()) {
            qInfo() << "[project] the saved backdrop picture" << backdropPicture << "is not there; using" << found;
            backdropPicture = found;
        } else {
            qWarning() << "[project] the saved backdrop picture is missing; the backdrop is turned off:" << backdropPicture;
            backdropPicture.clear();
            pictureLost = true;
        }
    }
    if (pictureLost && m_deferred.lighting.backdropMode == kBackdropImage) {
        m_deferred.lighting.backdropMode = kBackdropOff;
    }
    m_deferred.backdropImagePath = backdropPicture;
    m_deferred.applyTo(*m_renderer);
    syncBackdropImage();
    applyLights(doc.lights); // the light objects (the frame's notify tells the Lights tab)
    emit lightingRestored(m_deferred.lighting);
    emit toonRestored(m_deferred.toon);
    emit postRestored(m_deferred.post);
    emit environmentRestored(m_deferred.environmentPath.isEmpty() ? defaultEnvironmentPath()
                                                                   : m_deferred.environmentPath);
    emit backdropImageRestored(m_deferred.backdropImagePath);

    // 6. THE CAMERAS AND THE VIEWS. The scene cameras; then where each view stood and which one
    //    was looked through (the `views` object). A project from before the views says one
    //    framing and whether it was orthographic (the `camera` object): a perspective one is the
    //    Perspective view's, an orthographic one the flat view its angles are nearest to.
    m_deferred.cameras.clear();
    for (const SceneCamera& camera : doc.cameras) {
        SceneCamera restored = clampedCamera(camera);
        // Aimed at a figure the load left out: aimed at the last place it had (aimPoint).
        restored.aimModel = restored.aimModel >= 0 && static_cast<std::size_t>(restored.aimModel) < loadedPlace.size()
                                ? loadedPlace[static_cast<std::size_t>(restored.aimModel)]
                                : -1;
        restored.outline = soundSlot(m_deferred.collections, restored.outline);
        m_deferred.cameras.push_back(restored);
    }
    // THE SCENE PANEL: every model named and filed (one the file said nothing of goes last in
    // the first collection); in a project from before the panel the lights and the cameras
    // follow the models, in their own order; then what is hidden is handed to those who draw.
    syncOutlineModels();
    if (doc.collections.empty()) {
        for (SceneLight& light : m_deferred.lights) {
            light.outline = OutlineSlot{};
            light.outline.order = nextOutlineOrder(kRootCollection);
        }
        for (SceneCamera& camera : m_deferred.cameras) {
            camera.outline = OutlineSlot{};
            camera.outline.order = nextOutlineOrder(kRootCollection);
        }
    }
    ++m_outlineRevision;
    pushOutlineVisibility();
    ViewChoice choice;
    if (doc.views.present) {
        for (int slot = 0; slot < kViewSlotCount; ++slot) {
            const ProjectViewFraming& saved = doc.views.framings[static_cast<std::size_t>(slot)];
            if (!saved.present) {
                continue;
            }
            Camera::Framing framing;
            framing.target = saved.target;
            framing.yaw = saved.yaw;
            framing.pitch = saved.pitch;
            framing.distance = saved.distance;
            framing.roll = saved.roll;
            m_viewFramings[static_cast<std::size_t>(slot)] = framing;
        }
        if (doc.views.current == "camera") {
            if (doc.views.camera >= 0 && static_cast<std::size_t>(doc.views.camera) < m_deferred.cameras.size()) {
                choice = ViewChoice{ViewPreset::Camera, doc.views.camera};
            }
        } else {
            for (int slot = 0; slot < kViewSlotCount; ++slot) {
                if (doc.views.current == kViewKeys[slot]) {
                    choice.view = static_cast<ViewPreset>(slot);
                }
            }
        }
    } else {
        Camera::Framing framing;
        framing.target = doc.camera.target;
        framing.yaw = doc.camera.yaw;
        framing.pitch = doc.camera.pitch;
        framing.distance = doc.camera.distance;
        if (doc.camera.ortho) {
            float best = -2.0f;
            const glm::vec3 looks(std::cos(framing.pitch) * std::sin(framing.yaw), std::sin(framing.pitch),
                                  std::cos(framing.pitch) * std::cos(framing.yaw));
            for (int slot = 1; slot < kViewSlotCount; ++slot) {
                const Camera::Framing axis = defaultViewFraming(static_cast<ViewPreset>(slot));
                const glm::vec3       from(std::cos(axis.pitch) * std::sin(axis.yaw), std::sin(axis.pitch),
                                           std::cos(axis.pitch) * std::cos(axis.yaw));
                const float           alike = glm::dot(looks, from);
                if (alike > best) {
                    best = alike;
                    choice.view = static_cast<ViewPreset>(slot);
                }
            }
        }
        m_viewFramings[static_cast<std::size_t>(viewSlot(choice.view))] = framing;
    }
    m_view = choice;
    m_cameraPivotOf = -1;
    ++m_camerasRevision;
    applyView();
    announceView();

    // 7. THE VIEW — the shade mode the scene was saved in, by its name (ProjectView): a scene set
    //    up as a cartoon opens as a cartoon, where it used to open in PBR Shaded with its cartoon
    //    settings waiting. Set LAST, with every model in and the settings applied, and through
    //    the picker's own path (setShadeMode): the strip's picker follows, the Cartoon Shaded
    //    mode's cartoon maps are put in the making, and the Rendered row starts the render engine
    //    on the whole scene — or, in a copy without one, falls back to PBR Shaded and says why,
    //    exactly as choosing that row there does.
    //    A document that names NO mode (a project saved before the key) opens in THE DEFAULT
    //    MODE (kDefaultShadeMode, PBR Shaded) — as every project did before the key, and as the
    //    reset above (step 3) leaves the viewport, File -> New likewise — and so does a name
    //    this version has no row for (a newer version's mode), with a line in the log. Never
    //    "the mode the viewport happened to be in before the Open": what a file opens as must
    //    not depend on what was looked at before it.
    //    A view setting, like the camera's place: the mode alone never marks the document changed.
    int shadeMode = kDefaultShadeMode;
    if (!doc.view.shadeMode.empty()) {
        const int row = projectShadeModeRow(doc.view.shadeMode);
        if (row >= 0) {
            shadeMode = row;
        } else {
            qInfo().noquote() << "[project] the saved shading mode" << QString::fromStdString(doc.view.shadeMode)
                              << "is not one this version has: the scene opens in the default mode,"
                              << kShadeModes[kDefaultShadeMode].name;
        }
    }
    setShadeMode(shadeMode);

    setProjectPath(path);
    setProjectClean();
    requestUpdate();
    return 0;
}

QString VulkanWindow::projectPath() const { return m_project.path(); }
void VulkanWindow::setProjectPath(const QString& path) { m_project.setPath(path); }

bool VulkanWindow::isProjectDirty() const { return m_project.dirty(); }
void VulkanWindow::markProjectDirty() { m_project.markDirty(); }
void VulkanWindow::setProjectClean() { m_project.setClean(); }

} // namespace pose
