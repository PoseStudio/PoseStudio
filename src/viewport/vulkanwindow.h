// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow.h
 * @brief The QWindow that owns the Vulkan surface and the renderer, and turns every viewport
 *        gesture — camera, posing, pins, undo — into calls on the Qt-free engine.
 *
 * This is the bridge between Qt's windowing/event world and the Qt-free rendering/ + scene/
 * subtrees: it creates the per-window VkSurfaceKHR (via the app's QVulkanInstance), stands up
 * the VulkanContext + VulkanRenderer once the platform surface exists, pumps one frame per
 * UpdateRequest, and owns every interaction state machine the viewport has. It is never
 * parented into the widget tree directly — ViewportWidget wraps it with
 * QWidget::createWindowContainer(). The Vulkan objects' lifetime is tied to the platform
 * surface: they are torn down on SurfaceAboutToBeDestroyed, before Qt frees the surface.
 *
 * ONE class, MANY translation units (the armatureik.cpp pattern): input, IK, pose/undo, the
 * camera and the side tabs' edits all mutate the same private gesture flags and must all call
 * requestUpdate(), so they stay one class with this header as the single contract, split by
 * concern:
 *   - vulkanwindow.cpp              lifecycle: construction, Vulkan init/teardown/device loss,
 *                                   the remembered scene state and the import queue, expose /
 *                                   resize / the event-driven frame.
 *   - vulkanwindow_environment.cpp  the HDRI: default path, the off-thread IBL bake, lighting dials
 *                                   (and their undo entry).
 *   - vulkanwindow_input.cpp        mouse/wheel/key handlers — pure ROUTING into the gestures below,
 *                                   plus the object context menu and cursor→ray helpers.
 *   - vulkanwindow_camera.cpp       named views, the Blender-convention view hotkeys, projection.
 *   - vulkanwindow_ik.cpp           the full-body-IK drag loop (the 60 Hz tick, the release settle,
 *                                   wheel depth), the animated ground fall.
 *   - vulkanwindow_pose.cpp         pose edits as undo entries: commit, utilities, pins, save/load,
 *                                   delete, the Properties tab's joint dials and the joint mouse mode
 *                                   (B / S / T); the gate every edit passes (closeOpenPoseEdits).
 *   - vulkanwindow_undo.cpp         the unified undo / redo stack every edit commits into: its
 *                                   kinds of entry, applied by one body (swapUndoEntry).
 *   - vulkanwindow_models.cpp       deleting a model as an undo step: the model taken out of the
 *                                   scene alive and kept by its entry (parkedmodels.h), put back
 *                                   by Undo; and the one destruction of a model (eraseModel).
 *   - vulkanwindow_project.cpp      the document: File → New's scene reset, the .pss project saved
 *                                   and opened, its path and unsaved flag.
 *   - vulkanwindow_hair.cpp         a HAIR PRESET (a native .duf hair figure) fitted onto the
 *                                   figure being posed as an object of its own, ATTACHED to her
 *                                   (she is not re-imported), and taken off again — one undo
 *                                   entry each (setAttachments).
 *   - vulkanwindow_materials.cpp    the Materials tab: its view, its edit bracket (one undo entry
 *                                   a gesture), the texture slots and the overlays — decode,
 *                                   composite, bake, upload.
 *   - vulkanwindow_materialfile.cpp a material saved (.psm) and applied (.psm, a MaterialX
 *                                   document, a `.duf` shader preset), its ball icon rendered.
 *   - vulkanwindow_materialpreset.cpp a `.duf` MATERIAL PRESET (an object's named surfaces) put
 *                                   on the scene: each surface on the zone of that name of the
 *                                   object (or figure node) it is for, one undo step.
 *   - vulkanwindow_lights.cpp       the light objects: the list as an undoable edit, a marker's drag.
 *   - vulkanwindow_cameras.cpp      the scene cameras: the list as an undoable edit, the camera the
 *                                   viewport looks through and what navigating does to it.
 *   - vulkanwindow_outline.cpp      THE SCENE OUTLINE (scene/sceneoutline.h): the collections, each
 *                                   object's place and its three switches (two of visibility, one of selection), as undoable
 *                                   edits; what the Scene panel is shown and what it selects.
 *   - vulkanwindow_create.cpp       the Create menu's MADE objects: the primitives (scene/primitives.h)
 *                                   and the null, and a project's made again from their sources.
 *   - vulkanwindow_render.cpp       the scene captured for a render engine (captureRenderScene).
 *   - vulkanwindow_traced.cpp       the Rendered shade mode: the render engine's picture kept in
 *                                   step with the camera, the lighting and the scene.
 *   - vulkanwindow_toon.cpp         the cartoon renderer: its settings (remembered, undoable), the
 *                                   cartoon maps made in the background, a Cartoon render, the
 *                                   scripts' `toon`.
 *   - vulkanwindow_post.cpp         the post processing (lens effects, bloom, film grain): its
 *                                   settings (remembered, undoable), the picture's look pushed to
 *                                   the renderer, the scripts' `post`.
 *   - vulkanwindow_backdrop.cpp     the image backdrop: its picture (decoded and blurred off the
 *                                   GUI thread), its undo entry, the scripts' `backdrop`.
 *   - vulkanwindow_vr.cpp           VR Mode: the OpenXR session (vr/) — its state machine, the
 *                                   frame-wait thread, and the per-frame stereo render + mirror.
 *   - vulkanwindow_bench.cpp        the POSESTUDIO_IK_PERF / POSESTUDIO_IK_BENCH diagnostics.
 *   - vulkanwindow_script.cpp, vulkanwindow_script_commands.cpp, vulkanwindow_script_metrics.cpp
 *                                   the scripted in-app test (POSESTUDIO_IK_SCRIPT): the step
 *                                   driver, what each command does, what each metric reads.
 * The private section below is grouped under one banner a file. ONE RULE for the scripted test's
 * commands that drive a single feature (`render`, `render … cartoon`, `savematerial`,
 * `applymaterial`, `lamp`, `toon`, the `traced.*`, `toon.*` and `lamp*` metrics): each is DEFINED in
 * that feature's file, beside what it drives, and declared under the scripted test's banner.
 *
 * Gesture contracts (each learned from a real failure; see CLAUDE.md's viewport section):
 * rendering is EVENT-DRIVEN — every visual mutation calls requestUpdate(); camera drags gate on
 * m_pointer.activeDragButtons (buttons whose press was seen HERE), never on QMouseEvent::buttons(); a
 * plain left drag on a joint is the full-body-IK gesture and Ctrl+drag the SCOPED one (the
 * grabbed chain alone; by the hips, the figure moved as she is posed); the 60 Hz drag timer is
 * the SOLE IK solve driver (mouse moves only record the target);
 * a left press that never leaves the platform drag distance is a CLICK (model select); a release
 * hands off to an ANIMATED settle, a ground drop to an animated fall, and every other pose edit
 * closes those first (closeOpenPoseEdits) while a button-held drag REFUSES them (dragInFlight);
 * an operation that only READS the scene (a save, a render) lands the animations and ends no
 * gesture (landAnimatedEdits).
 */

#ifndef VULKANWINDOW_H
#define VULKANWINDOW_H

#include "rendering/selectionstyle.h" // SelectionStyle (Preferences → Selection: the outline, the joint highlight)
#include "scene/armaturetypes.h"    // PinPointRef (a joined pin's marker: its drag, its hover)
#include "import/decodedimage.h"    // DecodedImagePtr (the image backdrop's decoded picture)
#include "scene/camera.h"           // AxisView (the view hotkeys), Ray
#include "scene/ik/cursorfilter.h"  // IkCursorFilter (the drag target low-pass)
#include "scene/jointtransform.h"   // JointTransform (the joint page's view of the selected joint)
#include "scene/lightingsettings.h" // stored by value; applied to the renderer once it exists
#include "scene/scenelight.h"       // SceneLight (the light objects: the Lights tab)
#include "scene/sceneoutline.h"     // the Scene panel's outline: collections, places, visibility
#include "scene/cameralook.h"       // CameraLook (the camera's white balance and the post processing, on the picture)
#include "scene/postsettings.h"     // PostSettings (the post processing: stored by value, like the lighting)
#include "scene/primitives.h"       // PrimitiveKind (the Create menu's made objects)
#include "scene/scenecamera.h"      // SceneCamera (the scene cameras: the Properties tab)
#include "scene/headlamp.h"         // Headlamp (a scene camera's own light)
#include "scene/materialparams.h"  // MaterialView / MaterialParams (the Materials tab's view of the selected object)
#include "scene/projectfile.h"      // ProjectDocument (the .pss save/load state)
#include "scene/shademode.h"        // kDefaultShadeMode
#include "scene/toonsettings.h"     // ToonSettings (the cartoon renderer: stored by value, like the lighting)
#include "projectstate.h"           // ProjectState (the .pss document's runtime state)
#include "viewpreset.h"

#include <QElapsedTimer>
#include <QImage>
#include <QPointF>
#include <QWindow>

#include <glm/glm.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

class QColor;
class QSize;
class QTimer;
class QVulkanInstance;

namespace pose {

class OpenXrSystem;
class RenderSceneHolder;     // a scene frozen for a render engine (render/renderscene.h)
struct CartoonPicture;       // a Cartoon render's pixels (render/renderscene.h)
class RenderSnapshot;        // … and the viewport's own kind of one (rendersnapshot.h)
struct RenderSplatLayers;    // a scene's Gaussian splats as layers of a render (render/renderscene.h)
namespace renderapi {
struct Environment;
struct Material;
}
struct RenderMaterialContext; // what of a model's import says how its materials are read (scene/renderexport.h)
struct VrInput;
struct PointerLine;          // a VR controller's ray as the line overlay draws it (scene/lineoverlay.h)
struct DecodedImage;
struct DisplaceSettings;     // how a zone displaces in a render (scene/meshdisplace.h)
struct OverlayImage;         // a decoded overlay image, cropped (scene/overlaycompositor.h)
enum class OverlayImageKind; // … and what it is read as
class Model;
struct ParkedModels;         // the models a delete keeps alive for Undo (parkedmodels.h)
struct ModelOcclusionBake;   // a fitted hair's occlusion bake, snapshot to result (scene/model.h)
class Scene;
class VulkanContext;
class VulkanError;
class VulkanRenderer;
struct IkDiagnostics;
struct IkScript;
enum class ScriptFlow; // what a script command family answers the step driver (vulkanwindow_script_detail.h)
class Armature;        // the figure a scripted metric reads (scene/armature.h)

/**
 * @class VulkanWindow
 * @brief Hosts the Vulkan surface, owns the renderer, and runs every viewport interaction.
 */
class VulkanWindow : public QWindow {
    Q_OBJECT

public:
    /**
     * @param instance   The application-wide QVulkanInstance (owned by ViewportWidget).
     * @param apiVersion The Vulkan API version @p instance was created with (VK_API_VERSION_*).
     * @param shaderDir  Absolute path to the directory holding compiled *.spv files.
     */
    VulkanWindow(QVulkanInstance* instance, uint32_t apiVersion, QString shaderDir,
                 QWindow* parent = nullptr);
    ~VulkanWindow() override;

    /// Imports an OBJ into the scene. If the renderer isn't built yet (the window hasn't been
    /// exposed), the path is queued and loaded once initialisation completes. An interactive
    /// import closes every open pose edit first (an import selects the new model, and a settle
    /// still ticking would retarget to it).
    void importObj(const QString& path);

    /// Imports a native figure (`.duf`/`.dsf`) into the scene. Same queue-until-ready behaviour as
    /// importObj; routed to the FigureImportService.
    void importFigure(const QString& path);

    /// Imports a Gaussian splat scene (`.ply` / `.splat` / `.spz`) as a static model. Same queue-until-ready
    /// behaviour; routed to the SplatImportService.
    void importSplat(const QString& path);

    /// Whether the scene holds a posable figure (gates the pose save/load actions).
    bool hasPosableFigure() const;
    /// Saves / loads the posed figure's joint rotations to/from @p path. Returns false if there's
    /// no posable figure or the file can't be read/written. A save writes the pose as it RESTS (a
    /// settle or a fall still animating is landed first) and ends no gesture: mid-drag or
    /// mid-scrub it writes the pose as it stands. A load is an undoable pose edit
    /// (refused while a button-held drag owns the pose); before the renderer exists the path is
    /// queued and applied after the queued figure (open-with a .pose).
    bool savePose(const QString& path);
    bool loadPose(const QString& path);

    /// Writes the live scene state to @p path as a .pss project file (File → Save / Save As).
    /// False without a renderer or if the file can't be written. Like savePose it lands a settle
    /// or a fall and ends no gesture: Ctrl+S in the middle of a drag or a scrub saves the scene
    /// as it stands, and the gesture's own end marks the document changed again. @p reason
    /// (optional) receives why the scene was REFUSED as a document (projectfile.h: a value that
    /// is no finite number, with where it is); empty where the file could not be written.
    bool saveProjectFile(const QString& path, QString* reason = nullptr);

    /// Loads a .pss project file (File → Open): validates it atomically — the scene is only
    /// touched once the whole document has parsed — then resets the scene, re-imports every
    /// figure by its source path and restores pose + transform in document order, and applies
    /// environment + camera. @p recovered maps a missing source path to the caller's re-pointed
    /// replacement (link recovery); any source still absent lands in @p missing and the load is
    /// refused with the scene untouched. A source the caller maps to "" in @p recovered is
    /// SKIPPED — left out of the load — which is what the recovery dialog's Skip means. Returns
    /// 0 on success, 1 when sources are missing, -1 on failure with a human-readable @p error.
    /// Past the pre-flight nothing fails: a source whose IMPORT adds nothing (an unreadable file,
    /// or one with nothing to show) is left out like a skipped one, with a warning in the log.
    int loadProjectFile(const QString& path, const std::map<std::string, std::string>& recovered,
                        std::vector<std::string>& missing, std::string& error);

    /// Whether the renderer exists yet (it is built on the window's first expose). Until it
    /// does, loadProjectFile can only answer -1 "no renderer yet": a caller that opens a project
    /// at startup asks this to know that trying again a moment later will help.
    bool rendererReady() const { return m_renderer != nullptr; }
    /// The viewport's size in physical pixels (the swapchain's extent) — what "Viewport Size"
    /// means to a render.
    QSize pixelExtent() const;

    /// The .pss document this window last saved/opened ("" = unsaved).
    QString projectPath() const;
    void setProjectPath(const QString& path);

    /// Whether the scene has changed since the last save/open. Set by every scene-mutating
    /// gesture, cleared by a successful save (the close prompt and Save's no-op hint read it).
    bool isProjectDirty() const;
    void markProjectDirty();
    void setProjectClean();

    /// Sets the viewport shade mode (an index into the picker's table, scene/shademode.h).
    /// Remembered and applied once the renderer exists if it isn't built yet.
    void setShadeMode(int mode);
    /// The shade mode as it stands (the picker's row).
    int  shadeMode() const { return m_deferred.shadeMode; }

    /// Deletes the SELECTED object (the outlined one) — the Delete key and Edit → Delete: a
    /// selected light (one undo entry), else the selected model. No-op without a selection or
    /// before the renderer exists; a drag in flight is ended first. A deleted MODEL takes its own
    /// entries out of the undo history — its poses, its material edits — and leaves the rest
    /// (deleteModel); the delete itself is not undoable — but a piece ATTACHED to a figure (her
    /// hair) is taken off her, one undo entry, as Remove Hair is.
    void deleteSelectedObject();
    /// Whether anything is selected in the scene: a model (and with it, perhaps, a joint), or a
    /// light object.
    bool hasSelection() const;
    /// Drops the selection — a selected light, or the model and its joint
    /// (Scene::setSelectedLight(-1) / setSelectedModel(-1)); a settle, a landing bounce or an open
    /// edit is landed first, and nothing happens while a drag — a joint's or a light marker's —
    /// is held. Esc's default, from ViewportWidget's application-wide filter.
    void clearSelection();

    /// Resets the scene to a FRESH LAUNCH (File → New; the base of Open): models, camera,
    /// shade mode / skeleton / lighting / cartoon settings / light objects / HDRI back to startup
    /// defaults, history cleared — Ctrl+Z does not undo a New. Open pose edits are closed first
    /// (no settle/fall ticking at deleted models). Every side tab is told (lightingRestored,
    /// environmentRestored, toonRestored, the frame's notifies), whoever asked for the reset.
    /// No-op before the renderer exists.
    void resetToEmptyScene();

    /// Pose utilities (Edit menu / the joint context menu), each ONE undoable pose edit on the
    /// active figure — see runPoseUtility. "Limb" = the selected joint and everything below it.
    void resetSelectedJoint();
    void resetSelectedLimb();
    void resetPose();
    void mirrorPose();
    void mirrorSelectedLimb();

    /// THE TRANSFORM TAB's side of the selected joint (Armature::jointDial): its name and its
    /// three dials — Bend Forward, Bend Sideways, Twist — as the pose stands. Invalid without a
    /// renderer, a posable figure or a selected joint. jointTransformChanged says when to re-read.
    JointTransform jointTransform() const;
    /// A dial edit, as ONE undoable pose edit however many values it passes through (a scrub):
    /// begin — refused (false) while a button-held drag owns the pose; every self-completing edit
    /// is closed first and the pose snapshotted — then any number of setJointTransformDial, then
    /// end (the settled-pose hook and the undo entry; a no-op when nothing changed). A set without
    /// a begin opens the bracket itself; any other pose edit closes an open one (closeSettlingEdits),
    /// after which the panel's own end is a no-op.
    bool beginJointTransformEdit();
    /// Turns dial @p dial (0/1/2 = Bend Forward / Bend Sideways / Twist) of the selected joint to
    /// @p value on its 0-100 scale: an FK rotation through the limits and the collision stop, so
    /// the pose may rest short of the value — re-read jointTransform(). The other joints of a
    /// Shift+click selection turn with it by the same change, or, @p absolute, to @p value
    /// (Scene::setSelectedJointDial).
    void setJointTransformDial(int dial, double value, bool absolute = false);
    void endJointTransformEdit();
    /// THE FIGURE'S PLACE AND HEADING (the Properties tab's Transform group): the same bracket as the
    /// dials — one undo entry per scrub. `axis` 0/1/2 = x/y/z in world centimetres for the place;
    /// turn / tip / tilt in degrees for the rotation (see JointTransform::Figure).
    void setFigurePosition(int axis, double cm);
    void setFigureRotation(int axis, double degrees);
    /// The Properties tab's Scale rows: a static model's scale along its own @p axis (0 X, 1 Y,
    /// 2 Z; -1 all three), percent. The same bracket.
    void setFigureScale(int axis, double pct);
    /// THE DIMENSIONS GROUP (ObjectDimensions): the selection's size by axis — read when the
    /// Properties tab asks (a figure's costs a skin pass when her pose has moved) — and a static
    /// model's size set on one axis (its scale there), in the transform bracket.
    ObjectDimensions objectDimensions() const;
    void             setObjectSize(int axis, double metres);

    /// THE MATERIALS TAB (materialparams.h; scenematerials.cpp): what it shows for the SELECTED
    /// object — its materials, which of them are selected, and the active one's values as they
    /// stand and as imported. Invalid without a renderer or a selected object with meshes.
    /// materialViewChanged says when to re-read. (A "zone" in code is one material of its object.)
    MaterialView materialView() const;
    /// Selects the material the tab shows, it alone (a plain click in its list) — a selection,
    /// not an edit; an open material edit is closed first (it belongs to the materials it began on).
    void setMaterialZone(int zone);
    /// Selects materials @p zones with @p active the one the tab shows (the list's Shift and Ctrl
    /// clicks, a sweep): an edit on the tab then reaches every one of them. As setMaterialZone.
    void setMaterialZones(const std::vector<int>& zones, int active);
    /// A material edit, as ONE undoable edit however many values it passes through (a scrub):
    /// begin (refused without a renderer or a selected object; the object's materials are
    /// snapshotted), then any number of editSelectedMaterials — @p edit applied to EVERY SELECTED
    /// material, each its own (MaterialEdit: the material as it stands, as the bracket found it,
    /// as imported) — or editMaterials, the same on materials @p zones (the list's eye on a row
    /// that is not selected), then end (the undo entry and the dirty flag; a no-op when nothing
    /// changed). An edit without a begin opens the bracket itself; every other edit closes an
    /// open one (closeSettlingEdits), after which the panel's own end is a no-op. A material
    /// edit touches no pose.
    bool beginMaterialEdit();
    void editSelectedMaterials(const MaterialEdit& edit);
    void editMaterials(const std::vector<int>& zones, const MaterialEdit& edit);
    void endMaterialEdit();
    /// The selected materials back AS IMPORTED — their values and their texture slots (a map
    /// replaced, cleared or emptied by an applied material is the imported one again) — or,
    /// @p allZones, every material of the selected object: one undoable edit. The overlays stay
    /// (they are the object's), and so does each material's eye.
    void resetSelectedMaterial(bool allZones);
    /// THE TEXTURE SLOTS (vulkanwindow_materials.cpp; the tab's map thumbnails): slot @p map of
    /// every selected material replaced by the image file at @p source (decoded once, as an
    /// import's would be, and gutter-filled against every selected material that reads it),
    /// cleared (""), or put back to each material's imported map (kImportedTexture) — one undo
    /// entry (its own bracket, or the open edit's). False when the file cannot be read: the
    /// slots are left as they were.
    bool setMaterialTexture(MaterialMap map, const QString& source);
    /// The selected zone's PLAIN image in slot @p map as it stands (the decoded file, uncapped by
    /// nothing but the import's size cap; a roughness or metalness map with @p channel the one it
    /// reads), for the tab's thumbnails; null without one.
    std::shared_ptr<const DecodedImage> materialSlotImage(MaterialMap map, int* channel = nullptr) const;

    /// THE LIGHT OBJECTS (scene/scenelight.h; vulkanwindow_lights.cpp; the Lights tab): the
    /// scene's point, spot, area and sun lights. lights() is the list as it stands and
    /// selectedLight() the one selected (-1 = none: a light and a model are never selected
    /// together); lightsChanged says when to re-read either.
    std::vector<SceneLight> lights() const;
    int                     selectedLight() const;
    void                    selectLight(int index);
    /// Adds a light of @p kind — placed two metres from the subject on the viewer's side, above
    /// it and aimed at it, each new one a step further round — selects it and returns its index.
    /// One undo entry. Refused (-1) while a posing drag owns the selection.
    int addLight(LightKind kind);
    /// Removes light @p index. One undo entry.
    void removeLight(int index);
    /// A light edit, as ONE undoable edit however many values it passes through (a scrub of a
    /// dial, a drag of the marker): begin (refused while a drag owns the pose), any number of
    /// setLight, end — a no-op when nothing changed. A set without a begin opens the bracket
    /// itself; every other edit closes an open one (closeSettlingEdits).
    bool beginLightEdit();
    void setLight(int index, const SceneLight& light);
    void endLightEdit();
    /// Turns light @p index to shine at the subject (the active figure, else the whole scene)
    /// from where it stands. One undo entry (or the open bracket's).
    void aimLightAtSubject(int index);

    /// THE SCENE CAMERAS (scene/scenecamera.h; vulkanwindow_cameras.cpp; the Properties tab): real
    /// cameras the user adds — each a place, a direction and a lens — and may LOOK THROUGH (each
    /// is an entry of the View picker: selectView(ViewPreset::Camera, index)). cameras() is the
    /// list as it stands, shownCamera() the one SELECTED (a camera's row in the Scene panel, or
    /// one just made, while no model and no light is: the Properties tab shows it, its marker is
    /// the bright one and its depth of field is drawn; -1 with none), viewCamera() the one the
    /// viewport looks through (-1 in any other view); camerasChanged says when to re-read any of
    /// them. showCamera() SELECTS a camera (the model and the light selection let go).
    std::vector<SceneCamera> cameras() const;
    int                      shownCamera() const;
    void                     showCamera(int index);
    int                      viewCamera() const;
    /// Whether the scene has a light of its own (a key light above 0, a light object switched
    /// on): what a camera's headlamp in the Automatic mode reads (scene/headlamp.h). Its change
    /// is announced by camerasChanged too (the Properties tab says whether the headlamp is lit).
    bool                     sceneHasOwnLight() const;
    /// Adds a camera — standing where the view stands and seeing what it sees (stepped back
    /// along the view as its lens needs to keep the subject's size; a copy of the camera looked
    /// through, when one is) — named "Camera N", shows it in the tab and looks through it.
    /// Returns its index. One undo entry.
    int addCamera();
    /// THE CREATE MENU'S MADE OBJECTS (vulkanwindow_create.cpp; scene/primitives.h). A PRIMITIVE of
    /// @p kind is made at the origin, on the floor, as a static model like an imported one,
    /// named after its kind ("Cube", "Cube 2"), listed last in the first collection and
    /// SELECTED. A NULL is a place with nothing to draw, made at the origin likewise.
    /// Each returns the new model's index, -1 where nothing was made (no renderer, a posing drag
    /// in flight, the device out of room). Not undoable, as an import is not.
    int createPrimitive(PrimitiveKind kind);
    int createNull();
    /// Removes camera @p index (the viewport, looking through it, returns to Perspective). One
    /// undo entry.
    void removeCamera(int index);
    /// A camera edit, as ONE undoable edit however many values it passes through (a scrub of a
    /// dial): begin (refused while a drag owns the pose), any number of setCamera, end — a no-op
    /// when nothing changed. A set without a begin opens the bracket itself; every other edit
    /// closes an open one (closeSettlingEdits).
    bool beginCameraEdit();
    void setCamera(int index, const SceneCamera& camera);
    void endCameraEdit();

    /// THE SCENE OUTLINE (scene/sceneoutline.h; vulkanwindow_outline.cpp; the Scene panel): the
    /// scene's objects as a tree of collections. outlineView() is the tree as it stands — every
    /// collection, model, light and camera with its place, its name and its switches — and what
    /// is selected; outlineBones() a figure's bones, for the rows under her.
    OutlineView              outlineView();
    /// What is selected, as the outline names it (outlineView's selection, without the rows): what
    /// the Properties tab shows.
    OutlineSelection         selectedOutlineItem() const { return outlineSelection(); }
    std::vector<OutlineBone> outlineBones(int model) const;
    /// A row clicked: selects what it stands for, as a click in the viewport or the tabs would —
    /// a model (a figure becomes the one being posed), a figure's joint (@p bone), a light, or a
    /// camera (which the Properties tab then shows). A collection selects nothing in the scene.
    void selectOutlineItem(OutlineKind kind, int id, int bone = -1);
    /// SEVERAL JOINTS of figure @p model selected at once (the panel's multi-selection of bone
    /// rows): @p primary as selectOutlineItem selects a bone, and @p others with it as the joint
    /// group (Armature's THE GROUP: what Shift+click makes in the viewport). A bone of the face
    /// stands for the head; a finger's or a toe's joint is posed alone and joins no group (as the
    /// primary it is selected alone).
    void selectOutlineBones(int model, int primary, const std::vector<int>& others);
    /// Nothing selected: no model, no light, and no camera as the panel's row.
    void clearOutlineSelection();
    /// The edits, each ONE undo entry and refused while a posing drag is held: a new collection
    /// beside the others, after the last (returns its id, -1 if refused); a row renamed (an empty
    /// name is refused); a collection taken away (what is in it goes to the first collection; never
    /// the first one itself); one of a row's two visibility switches set; and the rows put where
    /// the panel's drag left them (an object's placement: a collection and an order in it; a
    /// collection's: its order among the collections, which are flat).
    int  addOutlineCollection();
    void renameOutlineItem(OutlineKind kind, int id, const QString& name);
    void removeOutlineCollection(int id);
    void setOutlineHidden(OutlineKind kind, int id, bool forRender, bool hidden);
    /// The same switch of SEVERAL rows set at once: one undo entry for them all.
    void setOutlineHiddenOf(const std::vector<OutlineRef>& rows, bool forRender, bool hidden);
    /// One of a row's three switches, for every row of @p rows, as ONE undo entry. @p off: hidden
    /// in the viewport, left out of renders, or not selectable by a click in the viewport.
    void setOutlineSwitchOf(const std::vector<OutlineRef>& rows, OutlineSwitch which, bool off);
    void arrangeOutline(const std::vector<OutlinePlacement>& placements);
    /// Deletes what a row stands for: a model (deleteModel), a light, a camera, a collection.
    void deleteOutlineItem(OutlineKind kind, int id);
    /// Deletes what SEVERAL rows stand for — in an order in which the ids named stay good (the
    /// last of each list first; the collections last). Each as deleteOutlineItem: an undo step
    /// each where a delete of its kind has one.
    void deleteOutlineItems(const std::vector<OutlineRef>& rows);
    /// Turns camera @p index to look at the subject from where it stands and focuses on it: the
    /// JOINT selected on the figure being posed (her middle with none; the whole scene's middle
    /// with no figure) — and makes that the camera's aim target (scenecamera.h's Keep Aimed);
    /// focusCameraOnSubject sets the focus distance alone. Each one undo entry (or the open
    /// bracket's). setCameraKeepAimed switches camera @p index's KEEP AIMED — switched on, it is
    /// aimed at the subject at once — one undo entry.
    void aimCameraAtSubject(int index);
    void focusCameraOnSubject(int index);
    void setCameraKeepAimed(int index, bool on);
    /// A model's place among the scene's models that are attached to none (the order a project
    /// writes them in: SceneCamera::aimModel), and the scene index of the model at such a place
    /// (-1 for none).
    int modelOrdinalOf(int sceneIndex) const;
    int modelAtOrdinal(int ordinal) const;

    /// A SAVED MATERIAL (scene/materialfile.h; vulkanwindow_materialfile.cpp). saveMaterialFile
    /// writes the selected zone's material — its values and the files of its maps — to the `.psm`
    /// file @p path. With @p copyTextures the maps are COLLECTED beside it (assets/assetstore.h:
    /// a file not already beside the material is copied into `.textures/<name>/`, an image that
    /// has no file of its own is written there), so the material's folder is all it needs;
    /// without, each map is named where it is and an image without a file is left out — but a
    /// map that is ONE CHANNEL of a packed file, or its file read inverted, is written out in
    /// either case: a file cannot be named for it.
    /// @p report says what was done with the maps. renderMaterialIcon pictures that material on a ball under a fixed studio
    /// light, @p size pixels square with a transparent background: path traced where there is a
    /// render engine (it runs to its end in a local event loop — not for the middle of a drag),
    /// else drawn by the built-in ball shader; @p renderer says which; a null image without a
    /// selected zone. applyMaterialFile puts a saved material on the selected zone as ONE
    /// undoable edit — every slot becomes what the file says, then the values; the zone's
    /// overlays stay. A map is looked for where the file says, then by its name beside the
    /// material and through its library (AssetStore::TextureResolver): @p relocatedMaps counts
    /// the maps found that way, @p missingMaps those found nowhere (their slots are left empty).
    /// False with @p error when there is nothing selected or the file is no material.
    bool   saveMaterialFile(const QString& path, bool copyTextures, QString* error = nullptr, MaterialSaveReport* report = nullptr);
    QImage renderMaterialIcon(int size, QString* renderer = nullptr);
    /// @p path may also be a MATERIALX document (`.mtlx`; scene/materialxfile.h): the material
    /// named @p material (the first where the name is empty) is applied the same way, and
    /// @p notes takes what the document says that a PoseStudio material does not carry. Or a
    /// content library's SHADER PRESET (a one-surface `.duf`; scene/shaderpresetfile.h): a whole
    /// surface is applied as a saved material is; a PARTIAL preset — one that names only part of
    /// a surface — changes the values and slots it names and leaves the zone's other slots as
    /// they are; @p notes takes what the preset's shader has and the material does not.
    /// materialNamesIn lists a file's materials: a MaterialX document's, and for a `.psm` or a
    /// preset the one, by the file's own name.
    /// Or a content library's MATERIAL PRESET (a `.duf` of an object's named surfaces;
    /// scene/materialpresetfile.h): applyMaterialPreset, below — every surface it names on the
    /// zone of that name, whichever object is selected.
    bool   applyMaterialFile(const QString& path, QString* error = nullptr, int* missingMaps = nullptr, int* relocatedMaps = nullptr,
                             const QString& material = QString(), QStringList* notes = nullptr);
    /// A MATERIAL PRESET put on the scene (vulkanwindow_materialpreset.cpp): each surface it
    /// names is put on the zone of that name of the object it is for — a plain preset on the
    /// selected object (the node of the selected zone first: an eyelash preset on her lashes), a
    /// HIERARCHICAL one per figure of the selected figure's hierarchy (her body, her eyelashes,
    /// the hair she wears), found by its node's name — setting what the preset names and leaving
    /// the rest. One undo step (an entry for each object it changes, undone together); the
    /// object it changed most is selected. False with @p error when no surface of the preset is
    /// a zone of anything in the scene. @p notes says which surfaces were not found and what the
    /// preset's shader has that a PoseStudio material does not.
    bool applyMaterialPreset(const QString& path, QString* error = nullptr, int* missingMaps = nullptr, int* relocatedMaps = nullptr,
                             QStringList* notes = nullptr);
    /// What the last applyMaterialPreset did, counted (the scripts' `matpreset.*`).
    struct MaterialPresetReport {
        int surfaces = 0;  ///< the surfaces the preset names
        int matched = 0;   ///< … that were found as a zone of something in the scene
        int zones = 0;     ///< zones whose material changed
        int models = 0;    ///< objects whose materials changed
        int unmatched = 0; ///< surfaces found nowhere
        int inert = 0;     ///< matched surfaces that set nothing a PoseStudio material reads
    };
    const MaterialPresetReport& lastMaterialPresetReport() const { return m_presetReport; }
    static QStringList materialNamesIn(const QString& path, QString* error = nullptr);

    /// A PRODUCTION RENDER's scene (vulkanwindow_render.cpp): what the viewport shows — every
    /// mesh as posed, its materials and maps with the overlays painted in, the camera as framed,
    /// the key light and the environment — frozen for a render engine and kept alive by the
    /// object returned (render/renderscene.h). Null before the renderer exists. The live scene
    /// is not touched afterwards: posing goes on while a render runs.
    std::shared_ptr<RenderSceneHolder> captureRenderScene();
    /// The LIGHTING half of that alone — the environment, the key light, the light objects, the
    /// floor's shadows (and the camera) — with no geometry: what an interactive render is handed
    /// when only the lighting changed (renderapi::kUpdateLighting).
    std::shared_ptr<RenderSceneHolder> captureRenderLightingOnly();
    /// WHAT A RENDER OF THE SCENE WOULD SHOW, AS A NUMBER (vulkanwindow_render.cpp): it changes
    /// whenever anything a render reads changes — a model added, removed, posed, moved, or its
    /// materials edited; the lighting dials, the light objects, the environment, the backdrop's
    /// picture; the camera and the viewport's size — and, with @p cartoon, the cartoon
    /// renderer's settings as well. While it is what it was when a render was captured, a render
    /// made now would show the same picture: the Render window greys its Render button then.
    /// Read off the live scene each time it is asked (a few dozen numbers); 0 before the
    /// renderer exists. A change undone between two readings is no change.
    std::uint64_t renderStamp(bool cartoon);
    /// THE OVERLAYS (materialoverlay.h; vulkanwindow_materials.cpp; the tab's Overlays section):
    /// the selected zone's overlay stack replaced by @p overlays — an overlay added, removed,
    /// moved, or one of its controls set — on EVERY zone painted on the zone's color map
    /// (MaterialView::overlayZones), the stack composited into the maps they bind. One undo entry
    /// (its own bracket, or the open edit's: a scrub's). False without a selected zone.
    bool setMaterialOverlays(const std::vector<MaterialOverlay>& overlays);
    /// An overlay image file decoded and cropped to where it does something (cached; re-read when
    /// the file changes) — what the compositor paints from and the tab's thumbnails show. Null
    /// when the file cannot be read.
    std::shared_ptr<const OverlayImage> overlayImage(const QString& path, OverlayImageKind kind);

    /// THE JOINT MOUSE MODE, as the rest of the application drives it (the mode itself is
    /// described with its members below). toggleJointModal is the B / S / T key (@p kind 0/1/2 =
    /// Bend / Side-Side / Twist, a JointDialKind) WHEREVER THE KEYBOARD FOCUS IS — the Edit menu's
    /// actions carry the keys application-wide: it turns the mode on for that dial of the
    /// selected joint, off again if it is the running one, or switches to it; true if the mode
    /// is on afterwards. moveJointModalTo is a mouse move that arrived at another window of the
    /// application (JointModalInput), in GLOBAL coordinates; confirm keeps the result (one undo
    /// entry), cancel puts the joint back as it was. All no-ops with the mode off.
    bool toggleJointModal(int kind);
    void moveJointModalTo(const QPointF& globalPos);
    void confirmJointModal();
    void cancelJointModal();
    /// The dial the mouse is turning (a JointDialKind), or -1 with the mode off.
    int jointModal() const { return m_modal.kind; }
    /// A scripted test owns the input (POSESTUDIO_IK_SCRIPT): real input is ignored meanwhile.
    bool scriptRunning() const { return m_script != nullptr; }
    /// The scripted test's `ui` / `app`: what ViewportWidget's hooks could NOT do with the request
    /// they are handling — no such widget, a widget of another kind than the verb drives, an
    /// unknown verb (@p failure: the script's line did nothing, and the run fails), or a disabled
    /// widget (said, not failed). Called from inside the request's own signal; the runner prints
    /// it in the run's log. A no-op without a script.
    void scriptUiProblem(const QString& problem, bool failure);

    /// THE RENDERED MODE (vulkanwindow_traced.cpp; the shade-mode table's `pathTraced` row): whether
    /// the viewport is showing the render engine's path-traced picture right now (false while a
    /// pose is being changed, while the engine catches up, and in every other shade mode).
    bool tracedShown() const;

    /// Toggles the skeleton overlay (the joint→parent bone lines drawn over the figure). Off by
    /// default — joints are grabbed directly on the figure — but they stay grabbable either way.
    /// Remembered and applied once the renderer exists if it isn't built yet.
    void setShowSkeleton(bool on);
    bool showSkeleton() const;

    /// Preferences → Selection (rendering/selectionstyle.h): the outline around the selected
    /// object / the highlight on the flesh a selected joint drives, in @p color (a display
    /// color) at @p opacity (0..1). An application preference, not scene state: remembered
    /// across the lazy renderer build AND across File → New.
    void setSelectionOutline(const QColor& color, float opacity);
    void setJointHighlight(const QColor& color, float opacity);
    /// ... and THE HOVER HIGHLIGHT (hoverJointAt, below): its color and opacity; an opacity of 0
    /// switches the hover off altogether (no pick is made for it).
    void setJointHover(const QColor& color, float opacity);

    /// THE VIEWS (viewpreset.h; vulkanwindow_camera.cpp). The viewport looks through ONE view at
    /// a time — Perspective, one of the six flat (orthographic) views, or a scene camera — and
    /// EACH VIEW REMEMBERS WHERE IT STANDS: leaving a view keeps its framing (where it looks,
    /// how close, how it is turned), and returning to it puts that framing back. Perspective
    /// orbits; a flat view pans, zooms and TURNS ON ITS OWN AXIS (it never becomes a perspective
    /// view); a camera's framing is the camera itself.
    ///
    /// selectView enters a view (@p camera is the scene camera's index for ViewPreset::Camera,
    /// ignored otherwise); setAxisView is selectView by the Camera class's name for a flat view.
    /// resetView is the HOME button: the CURRENT view back to its default position (a camera:
    /// back to the default three-quarter look at the subject, as one undoable edit). flipView is
    /// the view from the opposite side: Perspective and a camera turn half round the point they
    /// look at; Top / Bottom, Front / Back and Left / Right change places, carrying where they
    /// look. frameSelected re-aims the current view at the
    /// selected object (everything, with none). All remembered before the renderer exists.
    void       selectView(ViewPreset view, int camera = -1);
    void       setAxisView(AxisView view);
    void       resetView();
    void       flipView();
    void       frameSelected();
    ViewChoice currentView() const { return m_view; }

    /// Drops the posable figure onto the ground plane (the overlay's ground button): translates it
    /// so the current pose's lowest point rests at y = 0. A figure ABOVE the floor FALLS there —
    /// free fall from rest at 9.81 m/s² on real elapsed time (world units are metres, so a 1m drop
    /// lands in ~0.45s), animated on the fall timer; a figure sunk below the floor is lifted
    /// instantly (nothing falls upward). With a STATIC model selected (an OBJ, a splat scene) it
    /// is that model which is set on the floor — its bounds' lowest point, in one step, by its
    /// transform (no pose: no undo entry). No-op before the renderer exists or mid-drag.
    void groundFigure();
    /// The Soft Body Physics tab's settings changed: every figure re-posed with them.
    void applySoftBodySettings();

    /// Loads @p hdrPath as the lighting environment and re-bakes the IBL. Remembered and applied
    /// once the renderer exists if it isn't built yet. Decoding happens in this Qt layer.
    void setEnvironmentFile(const QString& hdrPath);

    /// Applies the live lighting/exposure dials (Environment panel). Remembered and applied once the
    /// renderer exists if it isn't built yet. Never registers undo itself — committed gestures do,
    /// via registerLightingUndo (live scrubbing pushes many intermediate states through here).
    void setLightingSettings(const LightingSettings& settings);

    // --- THE IMAGE BACKDROP (vulkanwindow_backdrop.cpp; scene/backdropimage.h) -----------------
    /// The picture shown behind the scene while the backdrop's mode is Image
    /// (LightingSettings::backdropMode): decoded and blurred off the GUI thread, then handed to
    /// the renderer. "" = none. Never registers undo itself (as setLightingSettings: the
    /// Environment tab's bracket does, through registerLightingUndo with the path before).
    void    setBackdropImage(const QString& path);
    QString backdropImage() const;

    /// Undoes / redoes the most recent committed edit (vulkanwindow_undo.cpp). Pose changes, the
    /// Environment tab's lighting edits, material edits, the light objects' edits and the Cartoon
    /// tab's settings share ONE chronological stack, so Ctrl+Z steps back through all of them in
    /// the order they were made. Reachable via Edit → Undo/Redo (any focus) and Ctrl+Z / Ctrl+Y or
    /// Ctrl+Shift+Z in the viewport; no-op while that stack side is empty or the renderer doesn't
    /// exist yet.
    void undo();
    void redo();

    /// Pushes a lighting undo entry: @p preEdit is the dial state before a committed Environment-
    /// panel gesture (scrub, type-in, restore button, restore-all). The panel calls this once per
    /// gesture; undoing the entry emits lightingRestored so the panel's widgets follow.
    void registerLightingUndo(const LightingSettings& preEdit);
    /// ... with the image backdrop's picture as it was before the gesture (@p preEditBackdrop):
    /// choosing a picture is a lighting edit — one entry for the picture and the mode — and
    /// undoing it puts both back (backdropImageRestored follows lightingRestored).
    void registerLightingUndo(const LightingSettings& preEdit, const QString& preEditBackdrop);

    // --- THE CARTOON RENDERER (vulkanwindow_toon.cpp; scene/toonsettings.h; the Cartoon tab) -----
    /// Applies the cartoon renderer's settings — what the "Cartoon Shaded" mode shows and a
    /// Cartoon render draws. Remembered and applied once the renderer exists if it isn't built
    /// yet; brought into their ranges. Never registers undo itself (as setLightingSettings).
    void                setToonSettings(const ToonSettings& settings);
    const ToonSettings& toonSettings() const { return m_deferred.toon; }
    /// Pushes a cartoon-settings undo entry: @p preEdit is what they were before a committed
    /// gesture of the Cartoon tab. Undoing it emits toonRestored so the tab follows.
    void registerToonUndo(const ToonSettings& preEdit);

    // --- THE POST PROCESSING (vulkanwindow_post.cpp; scene/postsettings.h; the Render window's
    //     Post Processing tab) ---------------------------------------------------------------
    /// Applies the post processing — the lens effects, the bloom and the film grain every view
    /// of the viewport shows and every render wears. Remembered and applied once the renderer
    /// exists if it isn't built yet. Registers no undo itself.
    void                setPostSettings(const PostSettings& settings);
    const PostSettings& postSettings() const { return m_deferred.post; }
    /// Pushes a post-processing undo entry: @p preEdit is what the settings were before a
    /// committed gesture of the tab. Undoing it emits postRestored so the tab follows.
    void registerPostUndo(const PostSettings& preEdit);
    /// A CARTOON RENDER: the scene as the cartoon renderer draws it, whatever mode the viewport
    /// shows, as a picture of @p width × @p height pixels through the viewport's camera — drawn
    /// offscreen by the viewport's own renderer (VulkanRenderer::renderCartoon), supersampled,
    /// without the grid, the overlays or the selection marks; @p transparent leaves the backdrop
    /// out. Blocks for the moment it takes. False with @p error when it cannot be made.
    bool renderCartoon(int width, int height, bool transparent, CartoonPicture& out, QString* error = nullptr);
    /// THE MAPS A CARTOON RENDER STILL LACKS, as a count — and, with @p start, put in the making
    /// in the background whatever mode the viewport shows (vulkanwindow_toon.cpp), so that the
    /// render need not make them itself with the application frozen. 0: none is lacking, or none
    /// can be made ahead (no renderer, VR Mode) — renderCartoon may be called.
    int cartoonMapsForRender(bool start);

    // --- VR Mode (vulkanwindow_vr.cpp) ----------------------------------------------------------
    /// Registers the headset found at startup (an OpenXrSystem owned by ViewportWidget, which
    /// created the Vulkan instance to its requirements). Must precede the renderer's creation
    /// (the first expose): the device is created on the headset's physical device with its
    /// extensions. Null = no VR this session. Whether VR Mode can start is published through
    /// VrSettings::setReady once the device exists.
    void setOpenXrSystem(OpenXrSystem* system);
    /// Starts / stops VR Mode (View → VR Mode). Returns whether VR is on afterwards; a failure
    /// to start, or a session the runtime ends, is announced through vrError. No-op before the
    /// renderer exists or without a headset.
    bool setVrMode(bool on);
    bool vrModeActive() const { return m_vr != nullptr; }
    /// Puts the user back in front of the figure, facing it (View → Recenter VR View) — applied
    /// at the next tracked frame. VR Mode also does this on its own as it starts.
    void recenterVr();

signals:
    /// Emitted when VR Mode starts or ends — by the user, or because the headset session was
    /// lost. The View menu's checkable entry follows it.
    void vrModeChanged(bool on);
    /// Emitted with a user-readable message when VR Mode could not start or was ended by the
    /// runtime. The shell shows it.
    void vrError(const QString& message);
    /// Emitted when the lighting dials were set by something other than the Environment tab — an
    /// undo or redo, a scene reset (File → New), a project opened, an HDRI pick's auto-aim: the
    /// settings are already applied to the renderer; the Environment panel listens (via
    /// ViewportWidget) to sync its widgets.
    void lightingRestored(const LightingSettings& settings);
    /// Emitted when the cartoon renderer's settings were set by something other than the Cartoon
    /// tab — an undo or redo, a project opened, File → New, a script: already applied; the tab
    /// listens (via ViewportWidget) to sync its widgets.
    void toonRestored(const ToonSettings& settings);
    /// Emitted when the post processing was set by something other than its tab — an undo or
    /// redo, a project opened, File → New, a script: already applied; the tab listens (via
    /// ViewportWidget) to sync its widgets.
    void postRestored(const PostSettings& settings);
    /// What the Cartoon Shaded mode is doing in the background, for the strip's status line:
    /// "Cartoon maps: 3 of 12" while its cartoon maps are being made (announceToonMaps); "" once
    /// none is pending, and in every other shade mode.
    void toonStatusChanged(const QString& text);
    /// What a fitted hair's shading is doing in the background, for the same status line:
    /// "Shading the hair…" while its occlusion is being baked (syncHairShade), "" otherwise.
    void hairShadeStatusChanged(const QString& text);
    /// Emitted whenever the viewport looks through another view (see selectView) — the View
    /// picker's button follows it. @p camera is the scene camera's index (ViewPreset::Camera), else -1.
    void viewChanged(pose::ViewPreset view, int camera);
    /// Emitted when cameras(), shownCamera() or viewCamera() has changed by ANY means — the
    /// Properties tab, navigating while looking through a camera, undo, a project opened, File → New
    /// (notifyCameras, from the rendered frame).
    void camerasChanged();
    /// Emitted when the joint mouse mode turns on (@p kind 0/1/2 = Bend / Side-Side / Twist, a
    /// JointDialKind: moving the mouse turns that dial of the selected joint) and when it ends
    /// (-1). The viewport strip shows a badge for the duration.
    void jointModalChanged(int kind);
    /// Emitted when what jointTransform() returns has changed — another joint (or none) selected,
    /// or the selected joint's pose moved by ANY means: a drag, the mouse mode, undo, a pose load,
    /// a reset, a dial. The Properties tab's joint page re-reads on it.
    void jointTransformChanged();
    /// The Rendered mode could not start, or its render engine failed: @p message says why (the
    /// shade mode is already back at PBR Shaded). The viewport's facade shows it.
    void tracedModeFailed(const QString& message);
    /// What the Rendered mode is doing, for the strip's status line ("Rendered: 48 / 128
    /// samples"); "" when the mode is off.
    void tracedStatusChanged(const QString& text);
    /// Emitted when what outlineView() returns has changed by ANY means — an object imported or
    /// deleted, a light or a camera added, a rename, a drag in the Scene panel, another selection,
    /// undo, a project opened, File → New (notifyOutline, from the rendered frame).
    void sceneOutlineChanged();
    /// Emitted when lights() or selectedLight() has changed by ANY means — the Lights tab, a drag
    /// of a marker, undo, a project opened, File → New (notifyLights, from the rendered frame).
    void lightsChanged();
    /// Emitted when what materialView() shows has changed — another object (or none) selected,
    /// another zone picked, or a zone's material edited by ANY means: a slider, undo, a project
    /// opened. The Materials tab re-reads on it (notifyMaterialView, from the rendered frame).
    void materialViewChanged();
    /// The scripted test's `uishot`: a picture of the application's WIDGETS (the side tabs — the
    /// native viewport is not in it) is wanted at @p path. ViewportWidget takes it.
    void uiShotRequested(const QString& path);
    /// The scripted test's `windowsize`: the application's main window is asked to take this
    /// size (logical pixels) — a resize as the user makes one, so a script reaches the paths a
    /// resize runs (the swapchain's rebuild, the Rendered mode's new picture size).
    void scriptWindowSizeRequested(int width, int height);
    /// The scripted test's `app`: input as it arrives at the APPLICATION with the viewport not
    /// focused — @p what is b / s / t (the Edit menu's action with that shortcut), esc / enter
    /// (a key to the main window), click / rclick (a press and release there) or move (@p delta
    /// pixels in @p steps mouse moves there). ViewportWidget makes the events.
    void appInputRequested(const QString& what, const QPointF& delta, int steps);
    /// The scripted test's `prefs <tab>`: the Preferences dialog is wanted on that tab — a
    /// preferences page driven through its own widgets (`ui`), pictured (`uishot` saves an open
    /// dialog as <name>_dialog.png) and closed by its Close button (`ui click preferences.close`).
    void preferencesRequested(const QString& tab);
    /// The scripted test's `asset` command: a file operation of the library browser (rename,
    /// duplicate, move, delete, export, install — AssetManagerWidget::runFileOperation), its
    /// paths made absolute against the run's folder.
    void libraryOperationRequested(const QStringList& words);
    /// The scripted test's `renderwindow [start|show|close]`: the Render window is wanted, for
    /// @p how (renderwindowrequest.h) — opened with nothing started (plain), as Render → Render
    /// Image does it (start), as Render → Show Render Window does it (show), or closed (close).
    /// Its controls carry `testId`s for `ui` (render.start, render.samples …) and `uishot` saves
    /// it as <name>_render.png.
    void renderWindowRequested(int how);
    /// The scripted test's `ui`: one of the application's WIDGETS driven in-process — the widget
    /// is the @p index-th (in creation order) carrying the dynamic property `testId` == @p id, and
    /// @p verb is click (a button), set (a scrub field to @p value), check (a checkbox to
    /// @p value >= 0.5) or pick (a picker's @p value-th entry), and call / post / type / key /
    /// scrub (tools/ikscripts/README.md has them all). No desktop input is involved: the
    /// widget's own slot runs, as a user's click would run it. What could not be done — no such
    /// widget, a widget of another kind, a disabled one — comes back through scriptUiProblem
    /// while the signal is being handled. And its metrics: @p what is count
    /// (how many widgets carry the id), value (a scrub field's value, a checkbox's 0 / 1, a
    /// picker's index) or enabled; @p ok false when there is no such widget. ViewportWidget
    /// answers both (the query synchronously: a direct connection on the GUI thread).
    void uiActionRequested(const QString& verb, const QString& id, int index, double value, const QString& text);
    void uiQueryRequested(const QString& what, const QString& id, int index, double* value, bool* ok);
    /// Emitted when the shade mode changes (a picker-table index, scene/shademode.h) — only a
    /// real change is announced (setShadeMode de-duplicates against m_announcedShadeMode). The
    /// viewport strip mirrors it into its shader picker.
    void shadeModeChanged(int mode);
    /// Emitted when the WINDOW itself changes the skeleton overlay's visibility — the scene reset
    /// of File → New and File → Open turns it off (setShowSkeleton announces nothing: its caller
    /// knows). ViewportWidget re-emits it as skeletonVisibilityChanged, which the View menu's
    /// entry and the strip's button mirror.
    void showSkeletonChanged(bool on);
    /// Emitted when the .pss document's state changes (a path was adopted, or the dirty flag
    /// transitioned) — ProjectState de-duplicates, so a pose edit on an already-dirty scene is
    /// not re-announced. ViewportWidget re-emits it for the window-title update.
    void documentChanged();
    /// Emitted when the WINDOW put a panorama up — a scene reset (File → New) or a loaded
    /// project (File → Open): @p path is the environment now in use (the default's when the
    /// document named none; "" = the procedural studio). The Environment tab's HDRI caption
    /// follows it — a caption, not a pick, so nothing re-bakes.
    void environmentRestored(const QString& path);
    /// Emitted when the WINDOW changed the image backdrop's picture — an undo, a scene reset, a
    /// loaded project, the scripted `backdrop`: @p path is the picture now ("" = none). The
    /// Environment tab's backdrop caption follows it.
    void backdropImageRestored(const QString& path);
    /// Emitted when the picture chosen as the backdrop could not be read (@p why: the decoder's
    /// word). Nothing is shown behind the scene but the flat backdrop until another is chosen.
    void backdropImageFailed(const QString& path, const QString& why);

protected:
    void exposeEvent(QExposeEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool event(QEvent* event) override;

    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    /// THE POINTER UNDER A LENS THAT BENDS THE PICTURE (a scene camera's distortion or fisheye:
    /// scene/cameralook.h). Every pick and drag reads the pointer against the UNBENT camera, so a
    /// real pointer's place is first taken to where the picture under it was read FROM. True —
    /// with the place — only for an event that came from the system while such a lens is on (a
    /// script's own events are aimed by the unbent camera already) and only where the lens shows
    /// anything (over a fisheye's dark surround the place is left as it is).
    bool pointerUnbent(const QEvent* event, const QPointF& position, QPointF& unbent) const;
    void keyPressEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    using PoseSnapshot = std::vector<std::pair<std::string, glm::vec3>>;

    // =========================================================================================
    // Lifecycle (vulkanwindow.cpp)
    // =========================================================================================

    /// Builds the context + renderer on the platform surface; safe to call repeatedly (no-ops
    /// once initialised or after a device failure). Applies the remembered scene state, kicks
    /// off the startup environment bake, and drains the import queue.
    void initializeVulkan();
    /// Tears down renderer + context (the surface stays valid) and resets every interaction
    /// state machine — a drag, settle, fall, open edit or joint mouse mode dies with the figure it
    /// acted on — and, with a scene lost, the undo history and the document's identity. Idempotent.
    void releaseVulkan();
    /// The ONE device-loss path (init, a frame, the environment upload, a cartoon map's upload, a
    /// VR frame): releases the Vulkan objects, marks the device failed so nothing retries every
    /// expose, and logs @p stage.
    void failDevice(const char* stage, const VulkanError& error);
    /// One frame, then schedules another only when the renderer says the swapchain was rebuilt
    /// (event-driven rendering — see renderFrame's comment).
    void renderFrame();
    /// Hands the renderer the current physical size + device pixel ratio and requests a frame
    /// (expose and resize both do exactly this).
    void syncRendererExtent();
    /// The renderer's scene — every posing/selection call goes through it. Requires m_renderer.
    Scene& scene() const;

    /// An import requested before the renderer existed, replayed in request order once it does
    /// (command-line "open with" hands several in a row — the order must survive).
    struct PendingImport {
        enum class Kind { Obj, Figure, Splat };
        Kind    kind = Kind::Obj;
        QString path;
    };
    /// The one import body: the interactive path (progress dialog) and the startup drain (no
    /// dialog — it runs inside the expose/init path, where a modal dialog's processEvents() could
    /// re-enter exposeEvent()/initializeVulkan()) share it. True if a model was added.
    bool runImport(const PendingImport& import, bool showProgress);
    /// The kind of import @p path is, by its extension (ImportFormats::routeOf: one answer for
    /// every caller that has only a path — a project's sources, the scripted `import`): a
    /// Gaussian splat scene, a static model, or — everything else, a file of no known kind too,
    /// whose import then says why it cannot be read — the figure route.
    static PendingImport::Kind importKindOf(const QString& path);
    /// Queues or runs an import depending on whether the renderer exists yet.
    void importOrQueue(PendingImport import);

    /// Scene state this window remembers on the renderer's behalf: chosen before the renderer
    /// exists (the picker/panel can be driven while the viewport is still hidden), and applied
    /// again to a renderer rebuilt on a re-created surface (after a device LOSS nothing is
    /// rebuilt). applyTo() pushes the live settings; the queues are drained by initializeVulkan().
    struct DeferredSceneState {
        int              shadeMode = kDefaultShadeMode; // picker-table index
        bool             showSkeleton = false;
        LightingSettings lighting;        // the live dials (also what undo restores from)
        ToonSettings     toon;            // the cartoon renderer's settings (scene/toonsettings.h)
        PostSettings     post;            // the post processing (scene/postsettings.h): a render's look, renderLook
        std::vector<SceneLight> lights;   // the light objects (scene/scenelight.h)
        std::vector<SceneCamera> cameras; // the scene cameras (scene/scenecamera.h)
        /// The Scene panel's collections (scene/sceneoutline.h): the root, and what the user added.
        std::vector<OutlineCollection> collections = defaultCollections();
        QString          environmentPath; // chosen HDRI (empty = the default at init)
        QString          backdropImagePath; // the image backdrop's picture ("" = none): vulkanwindow_backdrop.cpp
        std::vector<PendingImport> imports; // in request order
        QString          pendingPose;     // pose file to apply once the queued figure is loaded
        /// Applies shade mode, skeleton overlay, lighting dials, the cartoon settings and the
        /// light objects to a (fresh) renderer.
        void applyTo(VulkanRenderer& renderer) const;
    };

    /// Applies @p f to the renderer and requests a frame — the body of every "remember, apply,
    /// redraw" setter. No-op before the renderer exists (the remembered value applies at init).
    template <class F>
    void withRenderer(F&& f) {
        if (m_renderer) {
            f(*m_renderer);
            requestUpdate();
        }
    }

    QVulkanInstance* m_instance = nullptr; // borrowed
    uint32_t         m_apiVersion = 0;
    QString          m_shaderDir;
    bool             m_initialized = false;
    bool             m_deviceFailed = false; // init/frame/upload threw; don't spam retries
    // The viewport previews the scene's post processing (pushCameraLook): a test hook only — the
    // scripts' `postpreview on`, POSESTUDIO_POST_IN_VIEWPORT=1. Off: the post processing is the
    // rendered picture's alone.
    bool             m_postInViewport = qEnvironmentVariableIsSet("POSESTUDIO_POST_IN_VIEWPORT");

    std::unique_ptr<VulkanContext>  m_context;
    std::unique_ptr<VulkanRenderer> m_renderer;
    DeferredSceneState              m_deferred;
    SelectionStyle                  m_selectionStyle; // see setSelectionOutline (NOT in m_deferred: File → New resets that)
    int                            m_announcedShadeMode = kDefaultShadeMode; // last value announced via shadeModeChanged

    ProjectState m_project;      // the .pss document's runtime state (path + dirty, change signal)

    // =========================================================================================
    // Environment (vulkanwindow_environment.cpp)
    // =========================================================================================

    /// Decode + bake @p hdrPath off-thread, then swap it in on the GUI thread. @p autoAimKey:
    /// re-aim the key-light dials at the baked environment's dominant light when it lands — true
    /// for user-initiated HDRI switches (the shadow should follow the newly picked environment),
    /// false for the STARTUP bake, so the authored LightingSettings defaults are what a fresh
    /// launch actually shows.
    void beginEnvironmentBake(const QString& hdrPath, bool autoAimKey);
    /// The panorama to load when none was chosen (or the chosen one no longer exists):
    /// LibraryPaths::defaultHdri(). Empty = keep the procedural studio.
    QString defaultEnvironmentPath() const;

    quint64 m_environmentRequestId = 0; // ++ per HDRI request; a slower earlier bake with a stale id is discarded
    // How many bakes are IN FLIGHT: begun on a worker (beginEnvironmentBake) and not yet landed —
    // applied to the scene, dropped as superseded, or failed. While it is above 0 the scene is
    // still lit by the environment BEFORE the newest pick (at startup: the procedural studio), so
    // a scripted picture waits for 0 (scriptAwaitEnvironment). GUI thread only.
    int     m_environmentBakesInFlight = 0;
    // The panorama that LIGHTS the scene now — the last bake applied ("" = the procedural studio)
    // — and the factor its pixels were normalized by: a render engine reads the file itself and
    // must light by the same amount (captureRenderLighting).
    QString m_appliedEnvironmentPath;
    float   m_appliedEnvironmentScale = 1.0f;
    // … and, for a panorama the bake had to CLEAN (texels that are no light: environment.h), its
    // cleaned pixels — what a render engine is handed in place of the file. Null for a clean one.
    std::shared_ptr<const std::vector<glm::vec3>> m_appliedEnvironmentCleaned;
    int     m_appliedEnvironmentCleanedWidth = 0;
    int     m_appliedEnvironmentCleanedHeight = 0;

    // =========================================================================================
    // The image backdrop (vulkanwindow_backdrop.cpp)
    // =========================================================================================
    /// What the window has of the backdrop's picture: its decoded SOURCE (kept, so a Blur scrub
    /// only re-blurs) and the WORKING image the renderer is handed (backdrop::workingImage), each
    /// with what it was made from; the one decode job a time; a file that could not be read.
    struct BackdropState {
        QString         sourcePath;
        DecodedImagePtr source;
        QString         workingPath;
        float           workingBlur = -1.0f;
        DecodedImagePtr working;
        bool            jobRunning = false;
        bool            shownOnRenderer = false; // the renderer holds the working image's texture
        QString         failedPath;              // (not tried again until chosen again)
    };
    BackdropState m_backdrop;
    /// Whether the scene shows a picture behind it now: the mode is Image and a readable picture is chosen.
    bool backdropWanted() const;
    /// Brings the renderer's picture in step with the path and the dials: hands it the working
    /// image (or none), or starts the decode job that makes it. Called by every setter that may
    /// change what is wanted, and when the renderer is (re)built.
    void syncBackdropImage();
    /// The working image a RENDER lays its picture over: the one the renderer has, or — the
    /// worker not having caught up — made here at once. Null when no picture is wanted.
    DecodedImagePtr backdropWorkingNow();

    // =========================================================================================
    // Input (vulkanwindow_input.cpp) — the handlers ROUTE; the gestures live in the sections
    // below.
    // =========================================================================================

    /// The world-space picking ray through @p localPos (window pixels).
    Ray cursorRay(const QPointF& localPos) const;
    /// Selects and returns the figure joint under @p localPos (Scene::selectBoneAt — picks by
    /// bone body, independent of the overlay's visibility), or -1 on a miss (the selection is
    /// kept).
    int boneAt(const QPointF& localPos);
    /// Picks the object under @p localPos (window pixels) and, if a joint or model is hit, pops
    /// up the object context menu at @p globalPos: Pin/Unpin Joint (+ Unpin All), Reset Joint /
    /// Reset Limb / Reset Pose / Mirror Limb, and Delete (a figure clicked with no joint found:
    /// Reset Pose and Delete). No-op on empty space.
    void showObjectContextMenu(const QPointF& localPos, const QPoint& globalPos);
    /// A left CLICK (press + release without dragging) at @p localPos: selects the model under
    /// the cursor — the one the viewport outlines — or clears the selection on empty space.
    void selectModelAtClick(const QPointF& localPos);
    /// A plain left press on a JOINT released as a click (no solve moved the pose): where the model
    /// the cursor is ON at @p localPos is a piece ATTACHED to a figure — her hair, which a press
    /// sees through to the joint under it, so that a drag through the hair poses her — that piece
    /// is selected (with the zone under the click, for the Materials tab). True if it was.
    bool selectAttachmentAtClick(const QPointF& localPos);

    /// The mouse as the handlers of vulkanwindow_input.cpp last saw it.
    struct PointerState {
        QPointF lastPos; ///< The cursor at the last press or move (window pixels).
        // Buttons whose drag actually began with a press in this window. We gate camera moves on
        // this rather than QMouseEvent::buttons() so a modal dialog (e.g. the Import file picker)
        // can't leak a button-held move to us as it closes and snap the camera.
        Qt::MouseButtons activeDragButtons = Qt::NoButton;
        // A left press that hit no joint — the orbit gesture — may still turn out to be a CLICK:
        // while the pointer has not left the platform's drag distance of the press (leftPressPos)
        // nothing orbits, and released there it selects the model under the cursor
        // (Scene::pickModel: its surface) or, on empty space, clears the selection. The first move
        // beyond that distance makes it an orbit for good. The selected model is the one the
        // viewport outlines.
        bool    leftClickCandidate = false;
        QPointF leftPressPos;
        /// The left press held neither Shift nor Ctrl: released on a joint as a click, it may
        /// select the hair over that joint (selectAttachmentAtClick); a Shift or Ctrl click is
        /// the joint's alone.
        bool    leftPressPlain = false;
    };
    PointerState m_pointer;

    // =========================================================================================
    // Camera (vulkanwindow_camera.cpp)
    // =========================================================================================

    /// The default framing of a view — what the Home button returns it to.
    static Camera::Framing defaultViewFraming(ViewPreset view);
    /// Keeps the renderer's camera's framing as the CURRENT view's remembered one (a flat view's
    /// or Perspective's; a scene camera's framing is the camera, kept by cameraNavigated).
    void storeViewFraming();
    /// Puts the current view onto the renderer's camera: its remembered framing and projection,
    /// or the scene camera's place and lens; then the lighting as that view exposes it
    /// (pushLighting) and the camera markers. No-op before the renderer exists.
    void applyView();
    /// Enters @p choice. @p carried, when given, is the framing the view is entered WITH (it
    /// replaces the view's remembered one): a flip carries where the view looks to the other
    /// side, and the scripted tests' `view` keeps the framing as it always did.
    void enterView(ViewChoice choice, const Camera::Framing* carried = nullptr);
    /// Emits viewChanged if the view announced last is no longer the current one.
    void announceView();
    /// The viewport's camera was moved by the user (orbit, roll, pan, dolly, frame, flip): a
    /// scene camera looked through takes the new place (cameraNavigated), any other view counts
    /// as a camera change (noteCameraChange).
    void viewNavigated();
    /// The lighting dials as the current view EXPOSES them — the Environment tab's own, with a
    /// scene camera's exposure on top while the viewport looks through one — and the push of
    /// them to the Scene (which the viewport shades with and a render reads).
    LightingSettings viewLighting() const;
    void             pushLighting();
    /// THE HEADLAMP (scene/headlamp.h) as the current view has it — the scene camera looked
    /// through, in its mode, against the dials and the light objects as they stand (Automatic is
    /// lit only where the scene has no light of its own); unlit for the viewport's own views —
    /// and the push of it to the Scene. pushLighting and applyLights push it too.
    Headlamp viewHeadlamp() const;
    void     pushHeadlamp();
    /// THE VIEWPORT'S LOOK, made and handed to the renderer (vulkanwindow_post.cpp;
    /// scene/cameralook.h): the white balance and fisheye of the scene camera the viewport looks
    /// through — none for the viewport's own views. THE POST PROCESSING IS NO PART OF IT: it is
    /// the rendered picture's alone (renderLook), and the viewport keeps the bloom it always had
    /// (the post processing's defaults) — unless the scripts' `postpreview on` (or
    /// POSESTUDIO_POST_IN_VIEWPORT=1) asks it to preview the scene's, the same composite a
    /// Cartoon render is drawn through. Called wherever either changes (applyView,
    /// setPostSettings). No-op before the renderer exists.
    void pushCameraLook();
    /// THE RENDERED PICTURE'S LOOK: the camera's share as the viewport's, with the scene's post
    /// processing — what a capture hands the Render window (RenderSceneHolder::View::look) and
    /// what a Cartoon render is drawn through.
    CameraLook renderLook() const;
    /// Marks the project dirty for a camera move — ONLY when the "camera changes count as unsaved"
    /// preference is on (default off: framing is saved into the document, but fiddling with the
    /// view must not trip the close/New prompt). Every camera gesture funnels through this.
    void noteCameraChange();
    /// The in-viewport fallback for the View menu's app-wide shortcuts (Blender's numpad
    /// convention, number row + keypad with either NumLock state): true if @p event was a view
    /// key and was handled.
    bool handleViewHotkey(const QKeyEvent* event);
    /// Projects a world point to window coordinates (false if behind the camera).
    bool projectToScreen(const glm::vec3& world, QPointF& out) const;

    ViewChoice m_view;          // what the viewport looks through (Perspective at first)
    ViewChoice m_announcedView; // ... as viewChanged last said
    /// Each view's remembered framing (viewSlot: Perspective and the six flat views). The
    /// CURRENT view's entry is stale while the view is shown — the renderer's camera is the
    /// truth then, and storeViewFraming writes it back on the way out.
    std::array<Camera::Framing, kViewSlotCount> m_viewFramings;

    // =========================================================================================
    // Full-body IK drag, ground fall (vulkanwindow_ik.cpp)
    // =========================================================================================

    /// Wheel during a full-body-IK drag: how far the drag plane moves along the view direction
    /// per 120-unit notch, as a FRACTION of the plane's distance from the camera (~5cm framing a
    /// whole figure at the default 2.6m, millimetres in a close-up on a hand). Shared with the
    /// benchmark's ":depth" variant, which checks the geometry against it.
    static constexpr float kIkDepthPerWheelNotch = 0.02f;

    /// The 60 Hz drag timer's tick — the SOLE IK solve driver: re-issues the last (filtered)
    /// target while the button is held, so catch-up continues and settles even when the mouse
    /// stops moving (mouse-move events stop with it), and steps the animated release settle.
    void onIkTick();
    /// Issues the current (smoothed) IK target to the scene. Returns true if the solve actually
    /// changed the pose (the caller only requests a frame then). ONLY onIkTick calls this —
    /// solving per mouse event made the damped dynamics mouse-polling-rate-dependent.
    bool issueIkTarget();
    /// A left press on the joint under @p localPos: selects it and begins the gesture — a plain
    /// press the full-body-IK drag, @p scoped (Ctrl) the Ctrl+drag (IkScope::Part, resolved by
    /// the armature: the SCOPED drag of the grabbed chain alone for a limb, the head and neck or
    /// the spine, the FIGURE MOVE — the whole figure as she is posed, off the floor's contacts —
    /// for a grab of the hips, the digit's own drag for a finger or a toe). Returns false when
    /// no joint is under the cursor (the press is then the orbit/click gesture).
    bool beginJointGesture(const QPointF& localPos, bool scoped);
    /// A SHIFT + left press on the joint under @p localPos (THE GROUP, 2026-10-27): the joint joins
    /// the selection as its primary — the previous selection becoming the group's secondaries, a
    /// member pressed again becoming the primary — and a whole-body IK drag of the whole group
    /// begins through it (Armature::beginIkDrag). Released without a move it is a Shift+CLICK:
    /// a new joint stays added, a member is removed (m_ik.groupClickBone). Returns false when no
    /// joint is under the cursor.
    bool beginGroupGesture(const QPointF& localPos);
    /// Begins the IK drag of the selected joint (the drag plane anchored at its grab point) and
    /// starts the tick — the whole body's, or @p scoped the grabbed chain's alone — having taken
    /// the drag's UNDO SNAPSHOT (m_preEditPose) of the pose as it stood BEFORE the armature began:
    /// no caller snapshots. Returns false without a figure/selection — m_preEditPose untouched,
    /// unless the armature's begin posed before it gave up (a set-down): that pose change is
    /// then committed as an edit of its own.
    bool beginIkDrag(bool scoped = false);
    /// Mouse-up of an IK drag that moved the pose: hands off to the ANIMATED settle — the timer
    /// keeps ticking, each tick relaxing the body onto its pins (finishIkSettle then commits).
    void beginIkRelease();
    /// THE LEFT BUTTON CAME UP over an IK drag: a drag that moved the pose goes to its settle
    /// (beginIkRelease); a press that never moved it was a CLICK and ends with no settle and no
    /// entry (abortIkDrag) — a Shift+click on a member of the group taking that member out. The
    /// one body of mouseReleaseEvent and of the close-out of a drag whose release never reached
    /// this window (mouseMoveEvent). No-op with no drag in flight.
    void releaseIkDrag();
    /// Ends an IK drag WITHOUT a settle: a click on a joint (nothing moved), a stale drag whose
    /// release never reached this window, a delete mid-gesture. Commits the undo entry if the
    /// drag did move the pose — by a solve, or by its begin.
    void abortIkDrag();
    /// Completes the post-release IK settle NOW (ends the drag, runs the settled-pose hook,
    /// commits the undo entry). Called by the timer when the animated settle lands, and by any
    /// interaction that must not overlap it (a new press, undo/redo) to cut it short cleanly.
    void finishIkSettle();
    /// THE CAMERA-PARALLEL DRAG PLANE, for any drag in the viewport (the joint drag's, below).
    /// cameraPlaneHit intersects the cursor ray through @p localPos with the plane through
    /// @p planePoint parallel to the screen: true (with @p outWorld) on a hit in front of the
    /// camera. steppedPlanePoint is @p planePoint moved along the view by @p notches wheel notches
    /// (+ = away; kIkDepthPerWheelNotch of its camera distance a notch, never nearer than 10 cm to
    /// where the cursor's ray begins: the eye, or behind it in a zoomed-in orthographic view).
    /// The second requires m_renderer.
    bool      cameraPlaneHit(const QPointF& localPos, const glm::vec3& planePoint, glm::vec3& outWorld) const;
    glm::vec3 steppedPlanePoint(const glm::vec3& planePoint, float notches) const;
    /// cameraPlaneHit for the joint drag's plane (through m_ik.planePoint).
    bool dragPlaneHit(const QPointF& localPos, glm::vec3& outWorld) const;
    /// Records @p target as the raw drag target (seeding the cursor filter at the grab point on
    /// the first one). The tick consumes it.
    void setIkTarget(const glm::vec3& target);
    /// The IK drag's DEPTH control: moves the drag plane (m_ik.planePoint) along the view
    /// direction by @p notches wheel notches (+ = away from the camera) and re-derives the raw
    /// drag target from @p cursorPos (window coords) through the moved plane, so the grabbed joint
    /// stays under the pointer while its depth changes. Shared by wheelEvent and the scripted
    /// bench (POSESTUDIO_IK_BENCH=<bone>:depth), which exercises the same geometry with no
    /// desktop input. Returns false if the cursor ray missed the plane (target left unchanged).
    bool stepIkDepth(float notches, const QPointF& cursorPos);

    /// The full-body-IK drag's state (see the class comment for the gesture).
    struct IkDragState {
        // True while a PLAIN left-drag is full-body-IK-dragging the grabbed joint: the joint
        // follows the cursor in a camera-parallel plane through its grab point (planePoint,
        // world space — the mouse WHEEL moves that plane along the view direction during the
        // drag, the gesture's depth control), the body following via the FBIK solve (feet
        // pinned, auto-balanced).
        bool dragging = false;
        // True between IK-drag mouse RELEASE and the end of the ANIMATED release settle: the
        // timer keeps ticking, each tick relaxing the body one capped round onto its ground pins
        // (the old one-shot settle applied the whole landing in a single frame — a visible pose
        // pop at mouse-up). The settled-pose hook + the undo commit wait until it lands.
        bool settling = false;
        // A raw target has been recorded since the press (the first move or wheel seeds the
        // filter at the grab point).
        bool hasTarget = false;
        // True once a drag's solve has actually CHANGED the pose. A CLICK on a joint (select, no
        // motion) must be a no-op: without this gate the release still ran the settle onto the
        // drag's ground-healed pins, visibly shifting a hovering figure and committing an undo
        // entry for a gesture the user perceived as a click.
        bool      poseChanged = false;
        // The BEGIN of the drag itself changed the pose (a hovering figure's hanging feet set down
        // at the press: Armature::beginIkDrag) — an edit even if no solve follows, so a drag that
        // ends as a click still commits it (abortIkDrag).
        bool      posedAtPress = false;
        // The drag was begun by a MOUSE press in this window (mousePressEvent) — not by a VR
        // controller's trigger, the bench or a script. Only such a drag is ended by a mouse move
        // that shows the left button up (its release was lost: mouseMoveEvent), and only its
        // abort makes the rest of the held press inert (closeOpenPoseEdits).
        bool      byMouse = false;
        // THE GROUP: a Shift press on a joint that was ALREADY a member (or the primary) — released
        // as a CLICK, with no solve having moved the pose, it REMOVES that joint from the group
        // (beginGroupGesture / mouseReleaseEvent); -1 otherwise.
        int       groupClickBone = -1;
        glm::vec3 planePoint{0.0f};
        glm::vec3 lastTarget{0.0f};
        // The adaptive low-pass the raw cursor target goes through before each solve tick (see
        // cursorfilter.h): raw cursor positions carry pixel noise even when "held still". Shared
        // with the IK harness so the app and the tests run the identical loop.
        IkCursorFilter filter;
    };
    IkDragState m_ik;
    QTimer*     m_ikTimer = nullptr;

    /// Completes an in-flight ground fall NOW (applies the remaining drop, stops the timer):
    /// any interaction that reads the figure's place (a press, a save: landAnimatedEdits) calls
    /// this first.
    void finishGroundFall();
    /// The fall timer's tick: advances the free-fall curve on real elapsed time.
    void onFallTick();
    /// The ground drop as a pose edit: the settled-pose hook and its one undo entry, once she has
    /// landed (and her landing's bounce is over) or the fall was completed at once.
    void commitGroundDrop();

    /// The animated ground drop (groundFigure): WHICH model falls (the active figure at the
    /// button press; whatever could change the active figure lands the fall first, and the index
    /// keeps the remaining drop on the one that started falling), the height still to fall, how
    /// much has fallen so far, and the real-time clock the free-fall curve is evaluated against.
    /// ... and THE LANDING BOUNCE that follows a fall onto her feet (Armature::beginLandingBounce:
    /// the legs absorb the landing, deeper the faster she came down): on the same timer and
    /// clock, from the moment of the landing; finishGroundFall ends it like the fall.
    struct GroundFall {
        QTimer*       timer = nullptr;
        QElapsedTimer clock;
        float         height = 0.0f;
        float         dropped = 0.0f;
        int           figure = -1;
        bool          bouncing = false;  ///< The fall has landed and the bounce is in flight.
        float         landedAt = 0.0f;   ///< When it landed, seconds on the clock.
        float         lastT = 0.0f;      ///< The previous tick's time (the soft body's dt).
        bool          hangFeet = false;  ///< Feet a lift left hanging come flat through this fall (Scene::beginHangFeetLanding).
    };
    GroundFall m_fall;

    /// THE SOFT BODY RUNS ON (2026-12-08): the window's SOFT TAIL. A figure whose soft body still
    /// moves when its drag ends (finishIkSettle, abortIkDrag), when its fall or landing ends, or
    /// as a Transform dial, B / S / T or the Figure group moves it, is ticked here at 60 Hz until
    /// it rests — the application's armatures leave their springs to it
    /// (Armature::setSoftBodyTailOutside). While a drag or the fall of that figure runs, THEY tick
    /// it (the drag goes on from the springs as they are: a press no longer snaps a bounce to
    /// rest). A pose put in place from elsewhere — undo, a pose file, a pose utility — settles it
    /// (Armature::applyPose). Under a script the tail keeps script time (scriptWaitTick,
    /// scriptStep: IkScript::softTailLive).
    struct SoftTailEntry {
        int figure = -1;   ///< The model index.
        int ticks = 0;     ///< Ticks since it was (last) handed on.
        int minTicks = 0;  ///< Ticked at least this many before it may end (a change just made is felt at the next tick).
    };
    struct SoftTail {
        QTimer*                    timer = nullptr;
        std::vector<SoftTailEntry> figures;
    };
    SoftTail m_softTail;
    /// Hands model @p index's soft body to the soft tail if it still moves (or @p minTicks > 0:
    /// a change was just made that the next tick reads); else settles it. Restarts its count if
    /// it is already there.
    void continueSoftBody(int index, int minTicks = 0);
    /// The tail's timer: one tick (softTailStep), unless a script drives it.
    void onSoftTailTick();
    /// One tick of every figure in the tail that no drag or fall of its own ticks now; a figure
    /// that rests (or has run kSoftTailMostTicks) is settled and leaves. True if any was ticked.
    bool softTailStep();
    /// Whether model @p index's soft body is ticked by its own drag or fall right now.
    bool softBodyTickedElsewhere(int index) const;
    /// A change that is no drag is about to move the figure the Transform rows address: its soft
    /// body is primed before (Armature::primeSoftBody) and handed to the tail after.
    void primeDialSoftBody();
    void continueDialSoftBody();
    /// The model indices of the scene moved (a delete; a deleted model put back): the tail
    /// follows them.
    void softTailModelRemoved(int index);
    void softTailModelInserted(int index);

    // =========================================================================================
    // Pose edits, and the gate every edit passes (vulkanwindow_pose.cpp)
    // =========================================================================================

    /// (A light's drag is NOT one of these: it touches no pose.)
    /// A mouse-button-held pose gesture owns the pose right now (an IK drag: plain, Ctrl or Shift):
    /// every other pose edit — undo/redo, utilities, pins, a pose load, the view/delete keys —
    /// is REFUSED until its release. An IK drag in particular solves against pins captured at
    /// drag start, and re-posing underneath it would leave the solve fighting a stale stance.
    bool dragInFlight() const { return m_ik.dragging; }
    /// Any pose edit in flight: a held drag, the animated release settle, or an open dial edit
    /// (the joint page's, or the joint mouse mode's). The self-completing ones can be closed
    /// early by closeOpenPoseEdits().
    bool poseEditInFlight() const { return dragInFlight() || m_ik.settling || m_transformEdit; }
    /// THE GATE, in three widths — pick the narrowest that serves the caller:
    ///
    /// landAnimatedEdits() lands the two ANIMATIONS that complete on their own — the release
    /// settle and the ground fall (with its landing bounce), each committing its undo entry.
    /// What a READER of the scene needs (Save, Save Pose, a Cartoon render): the pose at rest,
    /// with every open bracket and a held drag left exactly as they are — a save in the middle
    /// of a scrub or a drag must not cut the gesture in two.
    void landAnimatedEdits();
    /// closeSettlingEdits() is that plus every open BRACKET closed — a dial edit (the Transform
    /// tab's or the joint mouse mode's, which is KEPT), a material edit, a light edit — so the
    /// caller acts on a settled scene and may take the pre-edit snapshots for an edit of its own.
    /// Leaves a live button-held drag alone: what a new interaction starts with.
    void closeSettlingEdits();
    /// closeOpenPoseEdits() is that plus the button-held drag: an IK drag still in flight — a
    /// STALE one whose release never reached this window, or a live one under an edit that
    /// cannot wait for it (File → New, an import, the context menu's Delete) — is aborted, and
    /// the rest of the mouse press that held it is nobody's (it must not go on as an orbit).
    /// Every discrete pose edit (undo/redo, utilities, pins, a pose load, delete, import) starts
    /// here so m_preEditPose can't be overwritten under an open bracket — the
    /// cross-figure/mis-bracketed undo entries of old.
    void closeOpenPoseEdits();

    /// Commits an undo entry for the pose edit bracketed by m_preEditPose (no-op if unchanged).
    void commitPoseUndo();
    /// Runs one reset/mirror utility as an undoable pose edit: refused while a drag owns the
    /// pose (the rig captured its pins and pose at drag start), every open edit is closed
    /// first, then the edit is bracketed with m_preEditPose/commitPoseUndo (a no-op when
    /// nothing changed — no selection, already at rest), correctives re-evaluate, and a frame is
    /// requested.
    enum class PoseUtility { ResetJoint, ResetLimb, ResetPose, MirrorPose, MirrorLimb };
    void runPoseUtility(PoseUtility what);
    /// Pin / unpin the selected joint, or drop every pin — each ONE undoable pose edit (pins
    /// ride in the pose snapshot as "@pin:" rows). Refused while a drag owns the pose.
    void togglePinSelectedJoint();
    void unpinAllJoints();
    /// PIN TOGETHER (Shift+P; the joint context menu): the selected joints — the Shift+click
    /// selection — are pinned TO EACH OTHER, pair by pair (Armature::togglePinSelectionTogether),
    /// or released when they all are already; with one joint selected its joined pins are
    /// released. One undoable pose edit; nothing happens, and nothing is recorded, when there is
    /// nothing to do. Refused while a drag owns the pose.
    void togglePinSelectionTogether();

    // --- THE PIN POINTS of the joined pins (2026-12-03): each end of a tie is attached at a
    // point of the body — its joint when the pin is made — and the point is MOVED BY DRAGGING ITS
    // MARKER over the figure: it goes to the middle of the body part under the pointer (in a
    // wrist, its middle, rather than on its skin), the mouse wheel takes it toward the
    // skin on the near or the far side, and the link simply redraws to its new length. Nothing is
    // posed and nothing holds the point back; the next drag keeps whatever distance it finds.
    // One undoable pose edit a drag (the points ride the pose snapshot: "@join1:" / "@join2:").
    /// The pin point whose marker is under @p localPos, or an invalid ref.
    PinPointRef pinPointAt(const QPointF& localPos) const;
    /// A left press on a pin point's marker begins its drag (true); false when none is there.
    bool beginPinPointGesture(const QPointF& localPos);
    /// The cursor moved with a marker held: the point goes to what the cursor is on (the first
    /// move that changes it takes the pose snapshot the undo entry will hold).
    void pinPointDragMove(const QPointF& localPos);
    /// A wheel notch with a marker held: the point's depth through the body part under it.
    void pinPointDragDepth(float notches, const QPointF& cursorPos);
    /// The button is up: the drag's one undo entry (none for a press that moved nothing).
    void endPinPointGesture();
    /// Plain hover (no button): the marker under the cursor is drawn lit, so it shows as a handle
    /// before it is pressed. Requests a frame only when what is lit changes.
    void hoverPinPoint(const QPointF& localPos);
    /// THE HOVER HIGHLIGHT (2026-12-31; rendering/selectionstyle.h): with no button held, the part
    /// whose joint a click at the pointer would select is lit faintly, so the user sees what a
    /// press will take hold of before pressing. The pick is the click's own (Scene::pickBoneAt —
    /// a few milliseconds: the figure is re-skinned on the processor), so a move only SCHEDULES it
    /// (scheduleJointHover: at most one pick every kJointHoverMs, at the pointer's latest place)
    /// and a frame is asked for only when what is lit changes. Nothing is lit while a drag, the
    /// joint mouse mode or a marker's drag owns the pointer, over a light's, a camera's or a joined
    /// pin's marker (a press there takes the marker), in VR Mode, with the preference off, or in
    /// a scripted run (whose pictures must not depend on where the real pointer is: the scripts'
    /// `hover` calls hoverJointAt itself).
    void scheduleJointHover(const QPointF& localPos);
    /// The pick, now, at @p localPos — and the highlight set or cleared by it.
    void hoverJointAt(const QPointF& localPos);
    /// No joint is lit by the hover, and a scheduled pick is dropped.
    void clearJointHover();
    struct JointHover {
        QPointF pos;              ///< the pointer's latest place, for the scheduled pick
        QTimer* timer = nullptr;  ///< single-shot: the throttle (made at first need)
    } m_jointHover;
    /// The marker's own menu entries: the point back at its joint / its pin released. Each one
    /// undoable pose edit; refused while a drag owns the pose.
    void resetPinPoint(const PinPointRef& ref);
    void removeJoinedPin(const PinPointRef& ref);
    // ---- Deleting a model, and bringing it back (vulkanwindow_models.cpp) ----------------------

    /// Deletes model @p index (the context menu's Delete, deleteSelectedObject and the Scene
    /// panel share it) as ONE UNDO STEP: every open edit is closed first, then the model is taken
    /// out of the scene ALIVE — a FIGURE with every piece attached to her — and kept by the
    /// step's entry (UndoEntry::models), which puts it back. A piece ATTACHED to a figure (her
    /// hair) is taken off her instead — one undo entry of its own kind (removeAttachment).
    void deleteModel(int index);
    /// The two halves of that step. takeOutModels: the models @p set names (each with what is
    /// attached to it now) leave the scene and are parked in the set — the cameras aimed at them,
    /// the soft tail, the selection follow. putBackModels: a parked set's models back at the
    /// places they had, selected and aimed at as they were.
    void takeOutModels(ParkedModels& set);
    void putBackModels(ParkedModels& set);
    /// Keeps what the history holds in deleted models within its budget: the latest delete
    /// always, and below the first older one that no longer fits the history ends.
    void trimParkedHistory();
    /// Lets every parked model go (the entries stay, empty): before the device is released.
    void releaseParkedModels();
    /// How many deleted models the undo stack keeps alive (the scripts' `parkedmodels`).
    int parkedModelCount() const;
    /// THE ONE DESTRUCTION of a model at @p index: the soft tail forgets it, the renderer deletes
    /// it (after the device has gone idle), its own history entries go and those of the models
    /// after it are re-indexed (historyModelErased), the project is marked changed. No cascade,
    /// no undo entry, no edit closed: the callers' (the hair's fitting and taking off, an undone
    /// fit, an import that failed half way).
    void eraseModel(int index);
    /// The history after the model at @p index was destroyed: its own entries dropped, the
    /// others' indices following — each in the index space of its own moment (a delete's entry
    /// between changes what an index means).
    void historyModelErased(int index);

    // The pose at the start of the bracketed pose edit that is open (or was the last): what
    // commitPoseUndo pushes as that edit's undo entry.
    PoseSnapshot m_preEditPose;

    /// Emits jointTransformChanged if the selected joint's transform differs from the one last
    /// announced. Called once per rendered frame: rendering is event-driven and EVERY pose or
    /// selection change requests a frame, so the frame is the one place that sees them all —
    /// no gesture has to remember the Properties tab.
    void notifyJointTransform();

    // The joint page's dial edit (beginJointTransformEdit .. endJointTransformEdit): open while
    // true, its pre-edit pose in m_preEditPose like every bracketed edit's. And the joint
    // transform last announced through jointTransformChanged (notifyJointTransform).
    bool           m_transformEdit = false;
    // The value last asked of each dial in the open bracket (setJointTransformDial): a Shift+click
    // group's other joints turn by the CHANGE in it, not by the change the primary's read-back shows.
    float          m_dialAsked[3] = {0.0f, 0.0f, 0.0f};
    bool           m_dialAskedValid[3] = {false, false, false};
    // A STATIC model's Figure rows (place, turn, scale) set its model TRANSFORM, which no pose
    // snapshot holds: the bracket's commit sees no pose change. So the open bracket remembers the
    // model it found selected (its index; -1: a figure's bracket, or none) and that model's
    // transform, and its end marks the document changed when the transform has moved.
    int            m_editStaticModel = -1;
    glm::mat4      m_preEditStaticTransform{1.0f};
    // A FIGURE's Scale (Model::setFigureScale) is her model transform too, beside the pose it
    // shifts: the bracket remembers the figure it found (-1: a static model's, or none) and her
    // transform, and its end pushes ONE Pose entry that carries both (UndoEntry::hasTransform).
    int            m_editFigureModel = -1;
    glm::mat4      m_preEditFigureTransform{1.0f};
    JointTransform m_announcedJointTransform;

    // THE JOINT MOUSE MODE (Blender's modal transforms): with a joint selected, B / S / T turns
    // on its Bend / Side-Side / Twist dial and MOVING THE MOUSE turns it — the limb goes the way
    // the mouse goes (the dial's sweep projected to the screen: Armature::jointDialSweep), or,
    // for a twist and for a bend that goes toward or away from the camera as the mode begins,
    // right is more and left is less. A LEFT CLICK (or Enter) keeps the result: one undo entry. Esc, a
    // RIGHT CLICK or the same key again puts the joint back as it was; another of the three keys
    // drops the running mode and begins that one. It is an open dial edit (m_transformEdit) with
    // the mouse as its scrub, so everything that closes one — a press elsewhere, undo, a pose
    // utility, a lost focus — keeps the result like a click. Refused while a drag owns the pose.
    // The keys and the mouse are the mode's WHEREVER they land in the application, not only over
    // the viewport: the Edit menu's actions carry B / S / T (toggleJointModal), and while the mode
    // is on JointModalInput hands this window the moves, clicks and Esc / Enter that arrive at
    // the application's other windows.
    /// B / S / T (@p kind a JointDialKind), with the cursor at @p cursor: toggles or switches the
    /// mode as described above. True if the mode is on afterwards.
    bool beginJointModal(int kind, const QPointF& cursor);
    /// The cursor moved to @p cursor with the mode on: turns the dial by the move.
    void jointModalMove(const QPointF& cursor);
    /// Where the mode's dial swings its limb's far end on screen, as the pose stands: the unit
    /// @p direction of a positive turn and the lever in pixels per radian. False with no swing
    /// to read (the mode off, the point behind the camera, a limb that does not move).
    bool jointModalSwing(QPointF& direction, double& leverPx) const;
    struct JointModal {
        int              kind = -1;              // the dial the mouse turns, or -1
        QPointF          cursor;                 // the cursor at the last move
        bool             follow = false;         // the limb follows the mouse (else left-right turns the dial)
        QPointF          direction{1.0, 0.0};    // the screen direction of "more", as last read
        Qt::MouseButtons swallow = Qt::NoButton; // presses the mode consumed: their releases are its too
    };
    JointModal m_modal;

    // =========================================================================================
    // The undo stack (vulkanwindow_undo.cpp)
    // =========================================================================================

    // One committed, undoable edit. A single stack holds every kind — a pose, the lighting
    // dials, an object's materials, the light objects, the cartoon settings, what a figure wears,
    // the scene cameras, the post processing —
    // so undo walks them together, in the order the user made them. Joint PIN toggles are pose edits too: the
    // snapshot carries the pins ("@pin:" rows), so undoing a pin or a drag restores the pins of
    // that moment. Every entry is an ABSOLUTE snapshot of what it replaces, never a delta.
    struct UndoEntry {
        enum class Kind { Pose, Lighting, Material, Lights, Toon, Attachments, Cameras, Post, Outline, Models };
        Kind             kind = Kind::Pose;
        PoseSnapshot     pose;        // the pre-edit pose  (kind == Pose)
        int              figure = -1; // which model the pose / materials / attachments belong to (kind == Pose / Material / Attachments)
        /// The figure's model transform then, where the edit changed it (kind == Pose; a figure's
        /// Scale: Model::setFigureScale) — restored with the pose. False: the pose alone.
        bool             hasTransform = false;
        glm::mat4        transform{1.0f};
        /// What the figure WORE — the pieces attached to her (a hair fitted or taken off), each its
        /// file and its material edits, in order (kind == Attachments). Undone, what differs is
        /// taken off or fitted again (setAttachments); she is never touched. Shared: an entry is
        /// copied as the stacks grow.
        std::shared_ptr<const std::vector<ProjectAttachment>> attachments;
        LightingSettings lighting;    // the pre-edit dials (kind == Lighting)
        QString          backdropImage; // ... and the image backdrop's picture then (kind == Lighting)
        std::vector<MaterialParams> materials; // the pre-edit zone materials, in mesh order (kind == Material)
        std::vector<SceneLight>     lights;    // the pre-edit light objects (kind == Lights)
        std::vector<SceneCamera>    cameras;   // the pre-edit scene cameras (kind == Cameras)
        int                         cameraShown = -1;  // ... the camera the tab showed then (kind == Cameras)
        int                         cameraLooked = -1; // ... and the one the viewport looked through (-1: none)
        ToonSettings                toon;      // the pre-edit cartoon settings (kind == Toon)
        PostSettings                post;      // the pre-edit post processing (kind == Post)
        /// The pre-edit outline (kind == Outline): the collections, every model's name and place
        /// (by its serial: a model deleted since is passed over), and the lights' and cameras'
        /// places by index. Shared: an entry is copied as the stacks grow.
        std::shared_ptr<const OutlineState> outline;
        /// The models a DELETE took out of the scene, kept alive, or — the same object in its
        /// other state, once the delete is undone — their places in the scene (kind == Models;
        /// parkedmodels.h, vulkanwindow_models.cpp). Shared by an entry and the one it turns into.
        std::shared_ptr<ParkedModels> models;
        /// Entries of ONE action that touched several objects (a material preset put on a figure
        /// and the hair she wears) share a group number; undo and redo step over a group at once.
        /// 0 = an entry of its own.
        int group = 0;
        /// In a group, the entry whose object is SELECTED once the whole group has been stepped
        /// over (each entry selects its own object as it is swapped, and the last one swapped is
        /// another object undoing than redoing): what the action itself left selected.
        bool groupLead = false;
    };
    /// The one undo/redo body: pops @p from, re-applies it, and pushes the state it replaced
    /// onto @p to. undo() and redo() are mirror images of each other through it.
    void swapUndoEntry(std::vector<UndoEntry>& from, std::vector<UndoEntry>& to);

    // Each committed edit pushes its pre-edit state where the edit is made: commitPoseUndo,
    // registerLightingUndo, commitMaterialUndo, pushLightUndo, pushCameraUndo, registerToonUndo,
    // registerPostUndo.
    std::vector<UndoEntry> m_undoStack;
    std::vector<UndoEntry> m_redoStack;
    /// The next UndoEntry::group handed out (1 and up).
    int m_nextUndoGroup = 1;
    /// swapUndoEntry for the entry on top of @p from and every entry under it of the same
    /// (non-zero) group: undo() and redo().
    void swapUndoGroup(std::vector<UndoEntry>& from, std::vector<UndoEntry>& to);

    // =========================================================================================
    // The Materials tab (vulkanwindow_materials.cpp): its view and edit bracket, the texture
    // slots, the overlays
    // =========================================================================================

    /// Emits materialViewChanged if what the Materials tab shows differs from what was last
    /// announced (Scene::materialViewKey: the selection, the zone, the zone count, the object's
    /// material revision — never the view itself, which is costly to build). Called where
    /// notifyJointTransform is: every rendered frame.
    void notifyMaterialView();
    /// Ends a material edit's bracket: pushes the pre-edit zone materials as one undo entry if
    /// anything changed (and marks the document dirty).
    void commitMaterialUndo();
    /// One edit's derived images by what they were made from, so the zones of one map (and the
    /// partner slots of one binding) are handed the SAME image — which the model then uploads
    /// once (SlotUploads). Lives for one call: the images are released with it, the textures
    /// stay. (A render capture uses one too: the zones of one map share one composite.)
    /// A key names the images a result was made from by their ADDRESS, so an entry keeps those
    /// images alive with it: while a key stands, the address it names cannot pass to another
    /// image (an undo that replaces several slots frees images in the middle of its one bake).
    struct OverlayBake {
        struct Entry {
            std::shared_ptr<const DecodedImage>              image;   // what was derived (null: nothing could be)
            std::vector<std::shared_ptr<const DecodedImage>> sources; // the images its key names, kept alive
            bool                                             used = true; // asked for since the last beginPass
        };
        std::map<std::string, Entry> entries;
        /// A bake KEPT from one render capture to the next (the Rendered mode's: see
        /// captureRenderSceneWith). Its keys also carry the overlay FILES' stamps (overlaid):
        /// nothing else would notice a file saved again between two captures.
        bool kept = false;
        /// The image filed under @p key, or null when none has been (a filed image may itself be null).
        const std::shared_ptr<const DecodedImage>* find(const std::string& key);
        /// Files @p image under @p key, made from @p sources (the images the key names); returns it.
        std::shared_ptr<const DecodedImage> put(const std::string& key, std::shared_ptr<const DecodedImage> image,
                                                std::vector<std::shared_ptr<const DecodedImage>> sources);
        /// A kept bake's capture: beginPass before it, dropUnused after — what the capture did
        /// not ask for goes, with the images it kept alive.
        void beginPass();
        void dropUnused();
    };
    /// Slots of ONE zone that change in the same edit (a saved material applied: every slot at
    /// once): a partner slot listed here is read as it WILL be, so the slots that share a packed
    /// binding — the parameter map's four, the layer map's four, the base color and its cutout —
    /// derive the same image, which is then made and uploaded once for the group.
    struct PendingSlots {
        struct Slot {
            bool                                set = false;
            std::shared_ptr<const DecodedImage> plain;
            int                                 channel = 0;
        };
        std::array<Slot, kMaterialMapCount> bySlot; // (indexed by MaterialMap)
    };
    /// What slot @p map of the mesh is to hold when its source is @p source ("" none,
    /// kImportedTexture the import's, else a file, which is decoded): @p plain (null = none) and
    /// the @p channel its value is read from. False when a file could not be read (logged).
    /// A decoded file is GUTTER-FILLED here, once, against the zone's own UV islands — as the
    /// import fills each image of its own once (texturedecode.h) — where the viewport samples
    /// the slot through those UVs and the zone's material leaves them where they are: the
    /// material it is to carry, @p standing (an edit that sets the values AFTER the slots hands
    /// it over), else the one it has. Never at a rebind: an overlay's scrub fills nothing.
    /// @p decodedInBatch (applySlotSources') makes the slots of one batch that read the SAME file
    /// the same way share one decoded image — a packed occlusion / roughness / metalness file is
    /// decoded and filled once for its three slots, not once a slot.
    /// @p fillUnion (a batch over SEVERAL zones of one model: applySlotSources' caller hands the
    /// same one to each) names, per file, the zones whose UV islands its image is filled against
    /// — every zone of the batch that reads it — so a map shared by four zones of a character's
    /// atlas is decoded once and filled once against all four, as the import fills it, where
    /// filled per zone it would be decoded four times into four different images.
    using DecodedSources = std::map<std::string, std::shared_ptr<const DecodedImage>>;
    using FillUnion = std::map<std::string, std::vector<int>>;
    /// Files DECODED AHEAD, across the cores, by an edit that is about to put many of them on
    /// many zones (a material preset, an undo or redo of one, a project's maps): by rawDecodeKey,
    /// each image as the decode gave it, and how many of the batch's decodes are still to take
    /// it. While m_predecoded points at one, decodeSlotSource TAKES an image from it — the last
    /// taker the image itself, an earlier one a copy (a taker inverts or gutter-fills it in place:
    /// one file read as a filled roughness map and as an unfilled lobe map is two images) —
    /// instead of reading the file.
    struct PredecodedImage {
        std::shared_ptr<DecodedImage> image; ///< null: the file could not be read (not read again)
        int                           uses = 1;
    };
    using Predecoded = std::map<std::string, PredecodedImage>;
    Predecoded* m_predecoded = nullptr;
    /// The key a file is decoded under for slot @p map (Predecoded): the file, and whether it is
    /// read as a cutout mask (and from which channel) or as color.
    static std::string rawDecodeKey(const std::string& path, MaterialMap map, int channel);
    /// Decodes AHEAD, across the cores, every file the batch @p changes (zone by zone of model
    /// @p model, each zone to carry its material in @p materials) is about to decode — what
    /// decodeSlotSource would read, counted by the distinct images it would make of it.
    Predecoded decodeAhead(int model, const std::vector<std::pair<int, std::vector<std::pair<MaterialMap, std::string>>>>& changes,
                           const std::vector<MaterialParams>& materials) const;
    bool decodeSlotSource(int model, int mesh, MaterialMap map, const std::string& source, std::shared_ptr<const DecodedImage>& plain,
                          int& channel, const MaterialParams* standing = nullptr, DecodedSources* decodedInBatch = nullptr,
                          const FillUnion* fillUnion = nullptr);
    /// Makes mesh @p mesh of model @p model carry in slot @p map what @p source says:
    /// decodeSlotSource, then bindSlot. False when a file could not be read. For ONE slot (the
    /// tab's choose / clear / restore); several slots of a zone go through applySlotSources.
    bool applySlotSource(int model, int mesh, MaterialMap map, const std::string& source);
    /// Several slots of one zone at once (@p changes: slot and source, as applySlotSource takes
    /// them), each packed binding made once for all of its slots that change and each file
    /// decoded once for all the slots that read it. Returns the slots whose file could not be
    /// read: they are left as they were.
    /// @p decoded and @p fillUnion: a batch over several zones of one model shares its decodes
    /// (decodeSlotSource); without them a call decodes for itself.
    std::vector<MaterialMap> applySlotSources(int model, int mesh, const std::vector<std::pair<MaterialMap, std::string>>& changes,
                                              OverlayBake& bake, const MaterialParams* standing = nullptr, DecodedSources* decoded = nullptr,
                                              const FillUnion* fillUnion = nullptr);
    /// The FillUnion of a batch: @p changes per zone of model @p model (mesh, slot, source), and
    /// the material each zone is to carry (@p materials, in mesh order) — a file goes to the
    /// zones whose slot reads it gutter-filled (decodeSlotSource's rule).
    FillUnion fillUnionOf(int model, const std::vector<std::pair<int, std::vector<std::pair<MaterialMap, std::string>>>>& changes,
                          const std::vector<MaterialParams>& materials) const;
    /// THE BATCH over several zones of model @p model: @p zoneSlots (per zone, its slot changes)
    /// with the files read ahead across the cores (decodeAhead), each decoded once and
    /// gutter-filled against every zone of the batch that reads it (fillUnionOf), each zone to
    /// carry its material in @p materials (mesh order: its Tiling decides the fill). Returns, per
    /// entry of @p zoneSlots, the slots whose file could not be read (left as they were).
    std::vector<std::vector<MaterialMap>> applyZoneSlots(
        int model, const std::vector<std::pair<int, std::vector<std::pair<MaterialMap, std::string>>>>& zoneSlots,
        const std::vector<MaterialParams>& materials, OverlayBake& bake);
    /// Binds slot @p map of the mesh to @p plain (+ @p channel, @p source recorded): derives the
    /// image the binding samples from the slot, its partner slots (as @p pending says they will
    /// be, else as they stand) and the zone's OVERLAYS, and applies it through the Scene.
    bool bindSlot(int model, int mesh, MaterialMap map, const std::shared_ptr<const DecodedImage>& plain, int channel,
                  const std::string& source, OverlayBake& bake, const PendingSlots* pending = nullptr);
    /// bindSlot with the slot as it stands (the overlays over it changed).
    void rebindSlot(int model, int mesh, MaterialMap map, OverlayBake& bake);
    /// @p base with the mesh's overlays that touch slot @p map painted over it (@p base itself
    /// when none does), made once per edit for the zones that share it.
    /// @p baseScale is the Metalness slot's: the zone's Metallic value, multiplied into the map
    /// before the overlays' metal is painted (compositeOverlays).
    /// @p forRenderer: the map as a RENDER ENGINE is handed it — the overlays' bump images stay
    /// in the BUMP map (the viewport alone carries them in its normal map: see kOverlaySlots).
    std::shared_ptr<const DecodedImage> overlaid(int model, int mesh, MaterialMap map, const std::shared_ptr<const DecodedImage>& base,
                                                 int channel, OverlayBake& bake, float baseScale = 1.0f, bool forRenderer = false);
    /// THE OVERLAYS' METAL: a zone whose overlays paint its metalness binds a parameter map baked
    /// for the zone's Metallic VALUE (Mesh::setMetalBaked). Re-bakes every zone of @p model whose
    /// value has moved off the one its map was baked for — after anything that sets material
    /// values: a slider, a reset, an undo.
    void syncOverlayBakes(int model);
    /// THE CHOSEN MAPS' GUTTER FILL follows the Tiling section: a map chosen from a file is
    /// filled exactly while its zone's material leaves the UVs where they are (decodeSlotSource
    /// has why). Reads again, by that rule, every chosen map of @p model whose zone has crossed
    /// the line since it was decoded — once at the crossing, nothing at any other step — after
    /// anything that sets material values, beside syncOverlayBakes.
    void syncChosenMapFills(int model);
    /// Gives mesh @p mesh the stack @p overlays and rebinds the slots whose composite it changes.
    void applyZoneOverlays(int model, int mesh, const std::vector<MaterialOverlay>& overlays, OverlayBake& bake);
    /// The project load's overlays: (mesh, stack) pairs of model @p model applied as one edit's
    /// worth of composites (no undo entry: the caller's).
    void setModelOverlays(int model, const std::vector<std::pair<int, std::vector<MaterialOverlay>>>& stacks);
    /// Every slot of every zone of @p model whose recorded source in @p materials (in mesh order)
    /// differs from the mesh's, and every slot whose overlays do — the undo swap's and the
    /// project load's texture half, run before the values are applied.
    void applyMaterialTextures(int model, const std::vector<MaterialParams>& materials);

    // THE MATERIALS TAB's edit (beginMaterialEdit .. endMaterialEdit): open while true, on the
    // model whose zone materials were snapshotted at the begin; and the key of the view last
    // announced through materialViewChanged (notifyMaterialView).
    bool                        m_materialEdit = false;
    int                         m_materialEditModel = -1;
    std::vector<MaterialParams> m_preEditMaterials;
    MaterialViewKey             m_announcedMaterialKey;
    // THE OVERLAYS' decoded images (overlayImage): by kind + path, each cropped to where it does
    // something, stamped with the file's time and size (re-read when it changes; a null image is
    // remembered too — an unreadable file is not retried at every scrub step), least recently
    // used out past a memory budget.
    struct OverlayCacheEntry {
        std::shared_ptr<const OverlayImage> image;
        qint64                              stamp = -1;
        qint64                              bytes = 0;
        quint64                             used = 0;
    };
    std::unordered_map<std::string, OverlayCacheEntry> m_overlayImages;
    quint64                                            m_overlayUse = 0;
    /// The chosen maps that were gutter-filled at their decode, by address — an entry counts
    /// while its image lives (syncChosenMapFills asks; the dead ones go at the next decode).
    std::map<const DecodedImage*, std::weak_ptr<const DecodedImage>> m_gutterFilled;

    // =========================================================================================
    // A saved material (vulkanwindow_materialfile.cpp)
    // =========================================================================================

    /// THE LIGHT A MATERIAL'S ICON IS MADE UNDER (renderMaterialIcon): the icon studio of
    /// scene/materialball.h as a render engine is handed it — never the scene's own environment
    /// nor a panorama of the library, so every icon is lit alike. Made per icon and let go with
    /// its render (a tenth of a second against 25 MB kept for the session).
    struct IconEnvironment {
        std::shared_ptr<const std::vector<glm::vec3>> pixels;
        int                                           width = 0;
        int                                           height = 0;
    };
    static IconEnvironment iconEnvironment();
    /// THE BALL AS A RENDER ENGINE IS HANDED IT (renderMaterialIcon's scene): one ball mesh
    /// (scene/materialball.h) wearing zone @p mesh of model @p model's material — through
    /// captureZoneMaterial, without its overlays: the same values and maps a render of the scene
    /// hands the engine — lit by @p light under @p lighting's dials, nothing behind it and no
    /// floor, seen through a long lens, @p pixels square. Null without such a zone.
    std::shared_ptr<RenderSnapshot> ballSnapshot(int model, int mesh, const IconEnvironment& light, const LightingSettings& lighting,
                                                 int pixels);

    /// See lastMaterialPresetReport.
    MaterialPresetReport m_presetReport;

    // =========================================================================================
    // The light objects (vulkanwindow_lights.cpp): the list, its edit bracket, a marker's drag
    // =========================================================================================

    /// Emits lightsChanged if the scene's light list or light selection moved since it was last
    /// announced. Called where notifyJointTransform is: every rendered frame.
    void notifyLights();
    /// The light whose marker is under @p localPos, or -1.
    int lightAt(const QPointF& localPos) const;
    int cameraMarkerAt(const QPointF& localPos) const; // the camera whose marker is under the cursor, or -1
    /// A left press on a light's marker: selects the light and begins a drag of it in the
    /// camera-parallel plane through where it stands. False when no marker is under the cursor.
    bool beginLightGesture(const QPointF& localPos);
    /// The cursor moved with a light's drag in flight: the light follows (the first move opens
    /// the edit's bracket). The wheel moves the drag's plane along the view (lightDragDepth).
    void lightDragMove(const QPointF& localPos);
    void lightDragDepth(float notches, const QPointF& cursorPos);
    /// The button is up: the drag's one undo entry (none for a press that never moved).
    void endLightGesture();
    /// Sets the list in both places it lives: remembered (m_deferred) and the Scene's.
    void applyLights(std::vector<SceneLight> lights);
    /// Pushes @p before — the list as an edit found it — as one undo entry; marks the document dirty.
    void pushLightUndo(const std::vector<SceneLight>& before);
    /// What a light is aimed at: the subject's upper middle (see lightAimPoint's definition).
    glm::vec3 lightAimPoint() const;

    struct LightDrag {
        bool      active = false; // a left press on a light's marker is held
        bool      moved = false;  // … and has moved the light (its edit is open)
        int       index = -1;
        glm::vec3 planePoint{0.0f}; // a point of the camera-parallel plane the light is dragged in
        glm::vec3 grabOffset{0.0f}; // the light's position less the cursor's point on that plane
        bool      tracks = false;   // it was aimed at the subject at the press: it stays aimed through the drag
    };
    LightDrag               m_lightDrag;
    /// A joined pin's marker held by the left button (beginPinPointGesture .. endPinPointGesture).
    struct PinPointDrag {
        bool        active = false;
        bool        moved = false; // ... and has moved the point (m_preEditPose is this drag's)
        PinPointRef ref;
        float       depth = 0.5f;  // how far through the body part under the cursor the point goes (0 near skin .. 1 far skin)
    };
    PinPointDrag            m_pinDrag;
    bool                    m_lightEdit = false; // beginLightEdit .. endLightEdit is open
    std::vector<SceneLight> m_preEditLights;     // the list as the open edit found it
    std::uint64_t           m_announcedLightsRevision = 0; // see notifyLights

    // =========================================================================================
    // The scene cameras (vulkanwindow_cameras.cpp): the list, its edit bracket, the camera looked through
    // =========================================================================================

    /// Emits camerasChanged if the list, the tab's camera or the camera looked through moved
    /// since it was last announced. Called where notifyLights is: every rendered frame.
    void notifyCameras();
    /// Sets the list (remembered in m_deferred): a view through a camera that is gone falls
    /// back to Perspective, the tab's camera is kept inside the list, the view is applied again
    /// (the camera looked through may be the one that changed) and the markers follow.
    void applyCameras(std::vector<SceneCamera> cameras);
    /// Pushes @p before — the list as an edit found it — as one undo entry; marks the document dirty.
    void pushCameraUndo(const std::vector<SceneCamera>& before);
    /// THE CAMERA LOOKED THROUGH FOLLOWS THE VIEWPORT: after the user orbits, pans, dollies or
    /// rolls the view, the scene camera takes the place and direction the viewport's camera now
    /// has — as an edit whose bracket a short timer closes, so one stretch of navigating is one
    /// undo entry (see the .cpp).
    void cameraNavigated();
    /// Sets @p camera where the renderer's camera stands — from @p framing seen through the
    /// viewport's own lens of vertical half angle @p viewHalfFov (0 = no step back: the camera
    /// is put exactly where the framing's eye is).
    void placeCameraAtFraming(SceneCamera& camera, const Camera::Framing& framing, float viewHalfFov) const;
    /// The scene cameras' markers handed to the Scene: every camera but the one looked through,
    /// the tab's drawn as the selected one.
    void syncCameraMarkers();
    /// KEEP AIMED (scenecamera.h): every camera that keeps its aim turned — and focused — at its
    /// target as the target stands now (the joint moved by a pose, the camera moved by the user).
    /// In place, no undo entry of its own (the aim is a function of the camera's place and the
    /// target's, both undone where they change); the camera looked through takes the view with
    /// it. Called by every rendered frame before it draws.
    void syncKeptAims();
    /// Where @p camera's aim target stands now (its model's joint, the model's middle, or its point).
    glm::vec3 cameraAimTargetNow(const SceneCamera& camera) const;
    /// Makes the subject Aim at Subject reads — the joint selected on the figure being posed, her
    /// middle with none, the scene's middle with no figure — @p camera's aim target.
    void recordCameraAimTarget(SceneCamera& camera) const;

    // The made objects (vulkanwindow_create.cpp).
    /// Makes the object @p source names ("primitive:<key>", "null:" — primitives.h) as the last
    /// model of the scene, at the origin, unnamed and unselected: what createPrimitive /
    /// createNull and a project's load share. Its index, or -1 (logged).
    int createFromSource(const std::string& source);
    /// createPrimitive's and createNull's body: the object made, named after @p baseName
    /// (uniqueModelName), filed in the outline, selected, the document marked changed.
    int createObject(const std::string& source, const std::string& baseName);
    /// @p base, or "@p base 2", "@p base 3" …: the first no model of the scene is called.
    std::string uniqueModelName(const std::string& base) const;

    // The scene outline (vulkanwindow_outline.cpp): the collections live in m_deferred; a model's
    // name and place on the Model, a light's and a camera's place in its own struct.
    /// Everything an outline edit can change, as one value: what its undo entry holds.
    OutlineState captureOutline() const;
    /// Makes the outline @p state (made sound first: a slot naming no collection goes to the
    /// root), pushes the visibility it implies and tells the panel.
    void applyOutline(const OutlineState& state);
    /// The tail of every outline edit: slots made sound, the visibility pushed, one undo entry
    /// if the outline differs from @p before.
    void finishOutlineEdit(const OutlineState& before);
    /// Gives every model the outline has not met a name and a place (the root collection, last),
    /// and pushes the visibility when the model list has changed. Cheap when nothing has.
    void syncOutlineModels();
    /// A model that a project, or an undone removal, brings back: the name it was listed under
    /// (empty: left to syncOutlineModels) and, where @p outlined, its place and switches.
    /// Whoever calls it hands on what is hidden afterwards (pushOutlineVisibility).
    void restoreOutlinePlace(int modelIndex, const std::string& name, const OutlineSlot& slot, bool outlined);
    /// What is hidden, all told, handed to those who draw: each model (its own switch, a
    /// collection above it, a hair's figure), the Scene's copy of the lights, the camera markers.
    void pushOutlineVisibility();
    /// The lights as the Scene draws them: the window's list with each light's two switches made
    /// the EFFECTIVE ones (lightsAsShown).
    std::vector<SceneLight> shownLights() const;
    /// The order that files a new row last in @p collection.
    int nextOutlineOrder(int collection) const;
    /// Tells the Scene panel when the outline or the selection has changed since it was last
    /// told. Called where notifyLights is: every rendered frame.
    void notifyOutline();
    std::string outlineKey();                    // what notifyOutline compares
    OutlineSelection outlineSelection() const;   // what is selected, as the outline names it
    std::uint64_t m_outlineRevision = 1;         // bumped by every outline edit
    std::uint64_t m_outlineModelsSeen = 0;       // Scene::modelsRevision as syncOutlineModels last saw it
    std::string   m_announcedOutline;            // see notifyOutline
    /// The camera selected (-1: none): cleared when a model or a light is selected, or the
    /// selection is. Delete then removes it; shownCamera() reads it. Set through setOutlineCamera,
    /// which tells the markers.
    int           m_outlineCamera = -1;
    void          setOutlineCamera(int index); // (-1, or an index out of range: none)

    bool                     m_cameraEdit = false; // beginCameraEdit .. endCameraEdit is open
    std::vector<SceneCamera> m_preEditCameras;    // the list as the open edit found it
    std::uint64_t            m_camerasRevision = 1; // bumped with the list, the tab's camera and the view
    std::uint64_t            m_announcedCamerasRevision = 0; // see notifyCameras
    bool                     m_announcedOwnLight = false;    // … and sceneHasOwnLight as last announced
    /// THE ORBIT'S PIVOT while the viewport looks through a camera: how far ahead of camera
    /// m_cameraPivotOf the point lies that an orbit turns about and a dolly approaches (the
    /// camera's focus distance when the view is entered; the navigation's own from then on).
    float                    m_cameraPivot = 0.0f;
    int                      m_cameraPivotOf = -1;
    QTimer*                  m_cameraNavTimer = nullptr; // closes the navigation's edit bracket

    // =========================================================================================
    // The cartoon renderer (vulkanwindow_toon.cpp): the cartoon maps, made off the GUI thread
    // =========================================================================================

    // THE CARTOON MAPS (scene/toonmap.h). syncToonMaps, from every rendered frame (and from a
    // batch as it lands): in the Cartoon Shaded mode, has the maps the scene lacks made on a
    // worker thread (one batch at a time; what it shows meanwhile is the map as painted, or the
    // cartoon map of a moment ago) and SAYS SO on the strip's status line (announceToonMaps).
    // makeToonMapsNow: the same, done before returning — a Cartoon render's and a scripted
    // `shot`'s, whose picture must be of the scene as the settings say. takeToonMaps binds a
    // finished batch (false where there was none to bind); finishToonMaps is the worker's
    // finished signal: the batch taken, the next put in the making, a frame asked for.
    // A PREVIEW FIRST: a run of map-making — the mode entered, a setting the maps are made with
    // moved (setToonSettings notes when) — begins with a PREVIEW PASS: syncToonMaps has every
    // map's small preview made, so the whole picture is the settings' at once and follows a dial
    // being scrubbed, and the full maps once the pass is through and the settings have stood
    // (wakeWhenToonSettingsStand is the one single-shot timer that brings the window back for
    // that). makeToonMapsNow and toonMapsPending speak of the FULL maps only: a picture never
    // shows a preview.
    void syncToonMaps();
    void makeToonMapsNow();
    void finishToonMaps(QObject* watcher);
    bool takeToonMaps(QObject* watcher);
    void wakeWhenToonSettingsStand(qint64 ms);
    /// THE STATUS LINE's word for @p waiting maps still to be made ("Cartoon maps: 3 of 12" —
    /// the map in the making, of how many this run began with; with @p preview "Cartoon maps:
    /// preview", through the preview pass; "" for none), announced through toonStatusChanged
    /// when it is another than the last.
    void announceToonMaps(int waiting, bool preview);
    /// How many base color maps of the scene still wait for the cartoon map the settings ask
    /// for — being made, or about to be. 0 outside the Cartoon Shaded mode, where none is made
    /// until a Cartoon render asks (cartoonMapsForRender). (The scripts' `toon.mapspending`.)
    int toonMapsPending() const;
    bool     m_toonMapsForRender = false; ///< a Cartoon render asked for the maps (cartoonMapsForRender): made in any mode until none is lacking
    QObject* m_toonMapWatcher = nullptr; ///< the batch in the making (a QFutureWatcher), null = none
    int      m_toonMapsInMaking = 0;     ///< how many maps that batch holds
    int      m_toonMapsWaiting = 0;      ///< how many maps waited when that batch was put in the making (itself among them)
    int      m_toonMapsTotal = 0;        ///< the status line's "of N": the most maps that waited at once in the run it counts (0: none runs)
    QString  m_toonStatus;               ///< the status line's text as last announced
    bool     m_toonMapsIdle = true;      ///< no map was lacking at the last scan: the next one that finds some begins a run
    bool     m_toonPreviewPass = false;  ///< the run's preview pass is on: previews are made, the full maps wait
    QElapsedTimer       m_toonMapsMovedAt;            ///< when the settings the maps are made with last moved (not started: never)
    QElapsedTimer       m_toonMapsRunClock;           ///< when the run began, or those settings moved under it (the trace's stopwatch)
    QTimer*             m_toonMapsSettle = nullptr;   ///< single-shot: a scan once those settings have stood (made at first need)
    const DecodedImage* m_toonPreviewLast = nullptr;  ///< the source of the last preview put in the making — for telling
    bool                m_toonPreviewLastEye = false; ///<   whose turn is next (never read through: the image may be gone)

    // =========================================================================================
    // The scene captured for a render engine (vulkanwindow_render.cpp)
    // =========================================================================================

    /// The device a render this window starts on its own uses (a material's icon, the Rendered
    /// mode): the one the Render window was last set to, if the engine still lists it, else the
    /// best there is (RenderSession::defaultDeviceId; "" = the processor).
    static QString preferredRenderDevice();
    /// captureRenderScene with the composites of the zones' overlays filed in — and, where
    /// @p bake is a kept one, taken from — @p bake.
    std::shared_ptr<RenderSceneHolder> captureRenderSceneWith(OverlayBake& bake);
    /// Fills @p snapshot's lighting half (captureRenderScene and captureRenderLightingOnly share it).
    void captureRenderLighting(RenderSnapshot& snapshot) const;
    /// Which of an object's two visibility switches a capture under way reads (the Scene panel's:
    /// sceneoutline.h): a FINAL render's (captureRenderScene sets it for its length) leaves out
    /// what is hidden in renders; the Rendered viewport mode's captures, which show the viewport,
    /// what is hidden in the viewport.
    bool m_captureForRender = false;
    /// renderStamp's memory: what a render reads, as last read, and the two stamps given for it
    /// (each moved on when its part was found changed).
    struct RenderStampModel {
        const Model*  model = nullptr;
        std::uint64_t pose = 0;      // Armature::skinVersion
        std::uint64_t materials = 0; // Model::materialRevision
        glm::mat4     transform{1.0f};
        bool operator==(const RenderStampModel& o) const {
            return model == o.model && pose == o.pose && materials == o.materials && transform == o.transform;
        }
    };
    struct RenderStampState {
        std::vector<RenderStampModel> models;
        std::uint64_t                 modelsRevision = 0; // Scene::modelsRevision: which models those addresses are
        LightingSettings              lighting;
        std::vector<SceneLight>       lights;
        Headlamp                      headlamp; // the camera's headlamp (its direction is the view's)
        QString                       environment;
        float                         environmentScale = 1.0f;
        QString                       backdrop;
        bool                          backdropShown = false;
        glm::mat4                     view{1.0f};
        glm::mat4                     projection{1.0f};
        Camera::Aperture              aperture; // a scene camera's depth of field (a Cycles render draws it)
        CameraLook                    look;     // … and its white balance and a fisheye's bend (the camera's share of the look: scene/cameralook.h)
        int                           width = 0;
        int                           height = 0;
        ToonSettings                  toon;
        PostSettings                  post;           // the post processing (a Cartoon picture has it drawn in)
        std::uint64_t                 sceneStamp = 0; // moved on when anything but the cartoon settings and the post processing changed
        std::uint64_t                 toonStamp = 0;  // … when the cartoon settings or the post processing did
        bool                          read = false;   // read at least once
    };
    RenderStampState m_renderStamp;
    /// DISPLACEMENT (scene/meshdisplace.h): whether zone @p meshIndex of model @p modelIndex
    /// displaces in a render — its Displacement layer on, a strength, and a height to read: its
    /// displacement map with (@p withOverlays) the overlays' displacement images painted in, or
    /// those alone on a level canvas — and with what: @p image (kept alive by the caller while
    /// it is read), the @p channel the height rides in, and @p settings.
    bool zoneDisplacement(OverlayBake& bake, int modelIndex, int meshIndex, bool withOverlays,
                          std::shared_ptr<const DecodedImage>& image, int& channel, DisplaceSettings& settings);
    /// … and one model's captured zones displaced: @p zones are (index into snapshot.geometry,
    /// mesh index) pairs — ALL of the model's captured zones, since a displaced zone holds the
    /// borders it shares with the others still.
    void displaceCapturedZones(RenderSnapshot& snapshot, OverlayBake& bake, int modelIndex,
                               const std::vector<std::pair<std::size_t, int>>& zones);
    /// What of @p model's import says how its materials are read by a renderer (renderexport.h),
    /// under the Environment tab's Subsurface dial: ONE definition for a render of the scene and
    /// for a material's ball.
    static RenderMaterialContext renderMaterialContext(const Model& model, float subsurfaceDial);
    /// ONE ZONE's material as a render engine takes it — the values (renderMaterial) and the
    /// zone's maps, entered into @p snapshot's images — for mesh @p meshIndex of model
    /// @p modelIndex. @p withOverlays paints the zone's overlays into the maps they touch, as a
    /// render of the scene shows them; without, the surface alone (a saved material's ball).
    /// Shared by captureRenderScene and the material ball's scene, so the two cannot differ.
    renderapi::Material captureZoneMaterial(RenderSnapshot& snapshot, OverlayBake& bake, int modelIndex, int meshIndex,
                                            const char* name, const RenderMaterialContext& context, bool withOverlays);
    /// The scene's Gaussian splats as a render's layers, drawn now at @p width × @p height
    /// (RenderSceneHolder::splatLayers; vulkanwindow_render.cpp). @p environment is the render's
    /// own description of the backdrop, @p floorShadows whether its floor catches shadows.
    /// @p backdrop: the IMAGE BACKDROP as the capture found it (the working image and the dials;
    /// a null image for none) — the layers' backdrop where @p withBackdrop, and with no splat
    /// scene the layers' whole content.
    struct BackdropCapture {
        DecodedImagePtr  working;       // the image backdrop's picture (null: none)
        bool             color = false; // … or the COLOR backdrop (its dials are the lighting's)
        LightingSettings lighting;
        float            frameSaturation = 1.0f;
    };
    std::shared_ptr<RenderSplatLayers> captureSplatLayers(int width, int height, const renderapi::Environment& environment,
                                                          bool floorShadows, const BackdropCapture& backdrop, bool withBackdrop);
    // The procedural studio's pixels as a render engine is handed them, made on first need
    // (RenderSnapshot::environmentPixels says why they are shared) — by studioEnvironmentPixels(),
    // which every reader goes through.
    const std::vector<glm::vec3>& studioEnvironmentPixels() const;
    mutable std::shared_ptr<const std::vector<glm::vec3>> m_studioEnvironment;
    mutable int                                           m_studioEnvironmentWidth = 0;
    mutable int                                           m_studioEnvironmentHeight = 0;

    // =========================================================================================
    // The document (vulkanwindow_project.cpp)
    // =========================================================================================

    /// The scene reset itself (resetToEmptyScene; loadProjectFile's step 3). @p environment is
    /// the panorama the new scene is to be lit by — a project's own — or "" for the default: ONE
    /// environment is decided and baked, where an Open used to bake the default and throw it away.
    void resetScene(const QString& environment);
    /// Gathers the live scene state into a .pss project document (saveProjectFile): every model's
    /// source path, pose snapshot, world transform and material edits, the lighting dials and the
    /// chosen HDRI's path, the light objects, and the camera framing. False without a renderer.
    bool captureProjectDocument(ProjectDocument& out) const;
    /// One model as a project writes it (captureProjectDocument's per-model part): its source,
    /// the pieces attached to it (captureAttachments), pose rows, pins, joined pins, root
    /// translation, transform and material edits.
    ProjectFigure captureProjectFigure(const Model& figure) const;
    /// @p model's Materials tab edits — every zone whose material differs from the imported one,
    /// each WHOLE (every value meant) with which of the zones of its name it is: what a project
    /// writes, and what the undo of a hair taken off gives back.
    static std::vector<ProjectMaterial> captureMaterialEdits(const Model& model);
    /// @p fig's state given to the model at @p modelIndex, freshly imported from fig's source
    /// (loadProjectFile's per-figure restore): the transform, the pose with its pins and joined
    /// pins, and the material edits (restoreProjectMaterials). The pieces attached to it are the
    /// caller's. False only where the graphics device failed on the way (failDevice has run,
    /// under @p what).
    bool restoreProjectFigure(int modelIndex, const ProjectFigure& fig, const char* what);
    /// @p materials given to the model at @p modelIndex — values, texture slots, overlays,
    /// smoothing — by zone key (a zone the model has not is left out): a figure's
    /// (restoreProjectFigure), a piece attached to one (a project's, an undone fit's). False only
    /// where the graphics device failed on the way (failDevice has run, under @p what).
    bool restoreProjectMaterials(int modelIndex, const std::vector<ProjectMaterial>& materials, const char* what);

    // =========================================================================================
    // The hair fitted onto a figure (vulkanwindow_hair.cpp)
    // =========================================================================================

    /// A HAIR PRESET file — a native `.duf` whose figure is fitted onto another (FigureFileKind::
    /// Wearable) and reads as hair (WearableInfo) — fitted onto the figure being posed
    /// (Scene::activeFigureIndex) as an object of its own ATTACHED to her (attachHairFile); she is
    /// not touched. A HAIRSTYLE REPLACES whatever hair was fitted before (a figure wears one
    /// hairstyle: trying them one after another must not pile them up); an ACCESSORY of one (a
    /// flower, hair sticks, a scalp: WearableInfo::hairstyle) is fitted BESIDE it. One undo entry.
    /// Interactive (@p showProgress), a refusal says why in a box (no figure; a figure of another
    /// format; a wearable that is no hair; strand-based hair; a file that cannot be read); every
    /// refusal is a line in the log. True when the scene changed. @p known: what isWearableFile
    /// read of the file, where the caller has asked already (the file is not read again for it).
    struct WearableInfo;
    bool fitHairFile(const QString& path, bool showProgress, const WearableInfo* known = nullptr);
    /// A FITTED HAIR'S SHADING IS BAKED IN THE BACKGROUND (2026-12-23; Model::occlusionStale).
    /// A hair's baked occlusion — its own self-shade and its shade on her head — is made at the
    /// fit where the hair is small enough to wait for (aobaker.h: kAoMostTriangles) and from
    /// the masks its file has. A DENSE hairstyle (over a million triangles of fibres and cards)
    /// was passed over and drawn with no shading at all — it read thin and pale, her scalp lit
    /// under it — and a hairstyle whose cut-outs come from a material preset applied AFTER the
    /// fit kept a bake made for solid quads. syncHairShade() (every frame, cheap while nothing
    /// is stale): once an attached model's cut-outs have stood kHairShadeStandMs with no
    /// material edit open, its bake is snapshotted here and cast on a worker (seconds; most of a
    /// minute for the densest), the status line saying so; finishHairShade() takes it in if the
    /// model still is what was snapshotted, and asks for the frame that shows it. A bake whose
    /// model went or whose cut-outs changed meanwhile is cancelled (and made again for what
    /// stands). A SCRIPTED RUN bakes on the spot before each `shot` instead
    /// (Scene::syncAttachedOcclusion): a shot must not depend on a worker's speed.
    void syncHairShade();
    void finishHairShade(QObject* watcher);
    /// Whether this run bakes in the background (always, but for a scripted run without
    /// POSESTUDIO_HAIR_SHADE_BACKGROUND=1), and whether a bake is under way or waited for (the
    /// scripts' `hairshading`, and what `hairshadewait` waits out).
    bool hairShadeInBackground() const;
    bool hairShadePending() const;
    /// Ends a bake under way without taking it (the renderer going; exit): the worker is told
    /// to stop and its result is dropped when it lands.
    void cancelHairShade();
    struct HairShade {
        QObject*                            watcher = nullptr; ///< the bake under way (a QFutureWatcher), null = none
        std::uint64_t                       serial = 0;        ///< ... of which model (Model::serial)
        std::shared_ptr<ModelOcclusionBake> bake;              ///< ... its snapshot and result
        std::shared_ptr<std::atomic<bool>>  cancel;            ///< ... told to stop
        std::uint64_t                       seenSerial = 0;    ///< the stale model last seen, and what it wanted
        std::string                         seenWants;
        qint64                              seenAtMs = 0;      ///< ... since when
        std::uint64_t                       failedSerial = 0;  ///< a bake that could not be made: not tried again
        std::string                         failedWants;       ///< for the same cut-outs
        QTimer*                             wake = nullptr;    ///< the frame asked for once the cut-outs have stood
    };
    HairShade m_hairShade;
    /// Takes every piece attached to the figure at @p index off her (the context menu's "Remove
    /// Hair", the scripts' `removehair`; asked of a piece, its figure's). One undo entry. True when
    /// the scene changed.
    bool removeHairFrom(int index);
    /// Takes the ATTACHED piece at @p index off its figure (Delete on a selected hair). One undo
    /// entry. False where @p index is no attached piece.
    bool removeAttachment(int index);
    /// THE ATTACH both fits and an undone removal are: @p path loaded against the figure at
    /// @p figure and added as a model ATTACHED to her (FigureImportService::attachInto). No undo
    /// entry. The new model's index, or -1 with @p failure saying why (a model added that the scene
    /// did not attach is deleted again).
    int attachHairFile(int figure, const QString& path, bool showProgress, QString* failure = nullptr);
    /// What the figure @p figure WEARS: each piece attached to her (Model::attachments), its file
    /// and its material edits (captureMaterialEdits) — an Attachments entry's state, and a
    /// project's.
    static std::vector<ProjectAttachment> captureAttachments(const Model& figure);
    /// THE UNDO BODY of an Attachments entry: the pieces attached to the figure at @p figure made
    /// @p target. A piece she wears whose file AND material edits the target names is kept; every
    /// other piece she wears is taken off; what the target names and she does not wear is fitted
    /// again, given its edits. A file that is gone or fails is left out (a line in the log; false).
    bool setAttachments(int figure, const std::vector<ProjectAttachment>& target, bool showProgress);
    /// Pushes an Attachments entry for the figure at @p figure: what she wore @p before the step.
    void pushAttachmentsUndo(int figure, std::vector<ProjectAttachment> before);
    /// What isWearableFile reads of a wearable file.
    struct WearableInfo {
        /// It reads as HAIR: one of its folders' names below its content library, its file's own
        /// name, or its figure's name or label (hair::nameIsHair) — such files' zones are called
        /// "Back1", "Bangs", "Cap" and say nothing.
        bool    hair = false;
        /// A HAIRSTYLE: its OWN name — its file's, or its figure's — reads as hair. A wearable that
        /// reads as hair only by the folder it lies in (the sticks, the flower, the scalp that come
        /// with a hairstyle) is an ACCESSORY of one: fitted beside the hair, where a hairstyle
        /// replaces it.
        bool    hairstyle = false;
        /// STRAND-BASED hair: a modifier generates its strands from guide curves when the scene is
        /// rendered (hasGeneratedStrands) — no surface PoseStudio draws.
        bool    strands = false;
        QString name; ///< Its figure's label (else its name), for a message.
    };
    /// Whether @p path is a native wearable file at all (FigureFileKind::Wearable) — and, in
    /// @p info, what of a hair it is. Reads the file. False for anything else (a character, a
    /// prop, a preset, a file that cannot be read).
    static bool isWearableFile(const QString& path, WearableInfo* info = nullptr);

    // =========================================================================================
    // Diagnostics (vulkanwindow_bench.cpp; see ikdiagnostics.h)
    // =========================================================================================

    // IK loop diagnostics (POSESTUDIO_IK_PERF=1) and the scripted IK benchmark
    // (POSESTUDIO_IK_BENCH=<bone>[:depth], e.g. lHand): the benchmark runs a plain (full-body-IK)
    // drag of that joint along a fixed cursor path with NO desktop input — the real timer, solve,
    // render, and present chain — and prints per-phase tick/frame intervals and the grabbed
    // joint's distance from the (virtual) cursor, then exits. This is how the loop's real rate
    // and the user-perceived lag are measured on the actual machine (the harness assumes 60 Hz
    // ticks). m_diag is null unless one of the env vars is set — the hot paths test only it.
    void startBench();
    void benchAdvance();
    void benchDepthNotch(int notch);
    void benchFinish();
    std::unique_ptr<IkDiagnostics> m_diag;

    // =========================================================================================
    // The scripted in-app posing test (POSESTUDIO_IK_SCRIPT=<file>, a figure on the command
    // line): camera views, REAL picks and presses at pixels, cursor drags in screen space
    // through the real drag plane, releases, pins, FK turns — each through the window's own
    // gesture functions, with NO desktop input — plus `report` (what a user would see, as
    // numbers) and `shot` (the rendered frame, read back from the GPU, as a PNG). Then it exits.
    // m_script is null unless the env var is set; tools/ikscripts/README.md is the reference.
    // Three files: vulkanwindow_script.cpp (the step driver), vulkanwindow_script_commands.cpp
    // (the command families), vulkanwindow_script_metrics.cpp (the metrics and `report`).
    // =========================================================================================
    void startScript();          ///< The first step, once a posable figure exists (polled).
    void scriptStep();           ///< Runs lines until one must wait for the app; the wait's end re-calls it.
    bool scriptPixelOf(const QString& spec, QPointF& px); ///< "<bone>[@share]" -> the pixel a user would click.
    void scriptWaitTick();       ///< One tick of a `wait`: advances a fall / landing in flight, then the next tick or scriptStep.
    void scriptSoftTailDrain();  ///< `softtail drain` (the default): the soft tail ticked to rest, a tick at a time, then scriptStep.
    bool scriptSoftTailPending() const; ///< A figure in the soft tail that no drag or fall of its own ticks.
    void scriptDragTick();       ///< One tick of a scripted move (from the IK tick, before its solve).
    void scriptSettled();        ///< A release's settle finished: the `release` line's wait is over.
    void scriptFrameRendered();  ///< A frame was presented after `shot`: save the capture, resume.
    /// A picture-taking command's first step: runs the application on while an environment bake is
    /// in flight. False (and a FAILED line for @p command, about @p subject) when none of it had
    /// landed after 20 s: the command is then given up.
    bool scriptAwaitEnvironment(const char* command, const QString& subject);
    /// THE COMMAND FAMILIES (vulkanwindow_script_commands.cpp): scriptStep asks each in turn for a
    /// line that is none of its own (`wait`, `tracedwait`, `expect`, `report`, `quit`). @p cmd is
    /// the line's first word in lower case, @p words all of them, @p line the line as written (a
    /// path with spaces is the rest of the line). See ScriptFlow for the answer.
    ScriptFlow scriptCameraCommand(const QString& cmd, const QStringList& words, const QString& line);
    ScriptFlow scriptPoseCommand(const QString& cmd, const QStringList& words, const QString& line);
    ScriptFlow scriptGestureCommand(const QString& cmd, const QStringList& words, const QString& line);
    ScriptFlow scriptMaterialCommand(const QString& cmd, const QStringList& words, const QString& line);
    ScriptFlow scriptDocumentCommand(const QString& cmd, const QStringList& words, const QString& line);
    ScriptFlow scriptUiCommand(const QString& cmd, const QStringList& words, const QString& line);
    ScriptFlow scriptPictureCommand(const QString& cmd, const QStringList& words, const QString& line);
    ScriptFlow scriptLightingCommand(const QString& cmd, const QStringList& words, const QString& line);
    ScriptFlow scriptPress(const QString& cmd, const QStringList& words); ///< `press` / `cpress` / `spress`: the pick, then the press path.
    ScriptFlow scriptOverlay(const QStringList& words);                   ///< `overlay …`: the Materials tab's Overlays section.
    void       scriptSayUiProblem(const char* command);                   ///< Prints (and counts) what scriptUiProblem was told.
    void scriptRender(const QStringList& words); ///< `render`: a production render, to its end, saved (vulkanwindow_render.cpp).
    void scriptSaveMaterial(const QStringList& words);  ///< `savematerial`: the zone's material and its icon (vulkanwindow_materialfile.cpp).
    void scriptApplyMaterial(const QStringList& words); ///< `applymaterial`: a saved material onto the selected zone.
    void scriptLamp(const QStringList& words);   ///< `lamp`: the light objects, driven as the Lights tab and the mouse drive them (vulkanwindow_lights.cpp).
    void scriptToon(const QStringList& words);   ///< `toon`: the cartoon renderer's settings, set as the Cartoon tab sets them (vulkanwindow_toon.cpp).
    void scriptBackdrop(const QStringList& words, const QString& line); ///< `backdrop`: the image backdrop's picture (vulkanwindow_backdrop.cpp).
    bool scriptBackdropMetric(const QString& name, double& value) const; ///< `backdrop.on`, `.image`, `.mode`, `.width`, `.height`, `.failed`.
    bool scriptToonMetric(const QString& name, double& value) const; ///< `toon.<key>`, `toon.<color>.<r|g|b>`, `toon.style` …
    void scriptPost(const QStringList& words);   ///< `post`: the post processing, set as its tab sets it (vulkanwindow_post.cpp).
    void scriptPostPreview(const QStringList& words); ///< `postpreview on|off`: the viewport previews it (a test hook).
    bool scriptPostMetric(const QString& name, double& value) const; ///< `post.<key>`.
    void scriptRenderCartoon(const QStringList& words); ///< `render <name> cartoon …`: a Cartoon render, saved (vulkanwindow_toon.cpp).
    bool scriptLampMetric(const QString& name, double& value) const; ///< `lamps`, `lampselected`, `lamp.<n>.<field>`.
    void scriptOutline(const QStringList& words, const QString& line); ///< `outline`: the Scene panel's edits, made as the panel makes them (vulkanwindow_outline.cpp).
    bool scriptOutlineMetric(const QString& name, double& value); ///< `outline.<quantity>` (vulkanwindow_outline.cpp).
    void scriptCamera(const QStringList& words);  ///< `camera`: the scene cameras, driven as the Properties tab drives them (vulkanwindow_cameras.cpp).
    void scriptCreate(const QStringList& words);  ///< `create <primitive key|null>`: what the Create menu's entry does (vulkanwindow_create.cpp).
    bool scriptCameraMetric(const QString& name, double& value) const; ///< `cameras`, `camerashown`, `cameraview`, `camera.<n>.<field>`, `view`, `view.<quantity>`.
    void scriptView(const QStringList& words);    ///< `view`, `viewpick`, `viewhome`, `viewflip`, `viewdrag`, `viewwheel` (vulkanwindow_cameras.cpp).
    /// A number `expect` can assert on (vulkanwindow_script_metrics.cpp): false for a name nothing
    /// knows. It hands the name to the family that owns it — each sets @p mine false for a name
    /// that is not its own; the figure's family takes whatever the others left.
    bool scriptMetric(const QString& name, double& value);
    bool scriptDocumentMetric(const QString& name, double& value, bool& mine);
    bool scriptPictureMetric(const QString& name, double& value, bool& mine);
    bool scriptMaterialMetric(const QString& name, double& value, bool& mine);
    bool scriptUiMetric(const QString& name, double& value, bool& mine);
    bool scriptFigureMetric(const QString& name, double& value);
    bool scriptSoftBodyMetric(const QString& key, const Armature& arm, double& value, bool& mine);        ///< `breastl` …, `buttl` …, `thighl` …
    bool scriptHairMetric(const QString& name, double& value, bool& mine); ///< `hairjoints` …: the active figure's own hair and every piece attached to her
    bool scriptFoldMetric(const QString& key, const Armature& arm, int bone, double& value, bool& mine); ///< `folds`, `fold<what>.<bone>`
    void scriptReport(const char* label); ///< `report`: what a user would see, as numbers.
    std::unique_ptr<IkScript> m_script;

    // =========================================================================================
    // VR Mode (vulkanwindow_vr.cpp)
    // =========================================================================================

    /// The session's poll timer tick: runs the OpenXR state machine (begin on Ready, end on
    /// Stopping, tear down on Gone) and starts/stops the frame-wait thread with it.
    void onVrPoll();
    /// The GUI-thread half of a VR frame: the wait thread has a predicted display time —
    /// beginFrame, locate the eyes, render both into the headset's images, endFrame, then
    /// request the desktop mirror. Strictly one frame at a time.
    void onVrFrameReady();
    /// Starts / stops the thread that blocks in xrWaitFrame (the ONE OpenXR call off the GUI
    /// thread, so the headset's pacing never stalls the UI).
    void startVrWaiter();
    void stopVrWaiter();
    /// Ends VR Mode: stops the wait thread, releases the eye targets and the session, emits
    /// vrModeChanged(false) and, with a non-empty @p error, vrError. Idempotent.
    void stopVr(const QString& error);
    /// Where the user should stand to look at the scene: in front of the framed bounds.
    glm::vec3 vrStandPoint() const;
    struct VrState; // complete only in vulkanwindow_vr.cpp (see m_vr below)
    /// THE CONTROLLERS (one frame's input, VrInput): locomotion on the play-space transform —
    /// the left stick walks head-relative, the right stick turns smoothly about the head — then each
    /// hand's pointer ray: a hover pick colors it and ends it on the joint, the trigger is the
    /// LEFT MOUSE BUTTON (a press on a joint selects it and begins the full-body-IK drag of it,
    /// the grabbed point then carried on the ray at its grab distance while the trigger is held,
    /// the right stick's Y pushing/pulling it; a press on empty space click-selects the model
    /// under the ray or clears the selection), the face button pins / unpins the selected joint,
    /// the menu button recentres. Called per VR frame before the eyes are located, so the frame
    /// shows the move.
    void applyVrInput(VrState& vr, const VrInput& input, float dt, int64_t time);
    /// … its three steps, in order: the buttons (undo, redo, ground, pin, recentre), the sticks'
    /// locomotion, and — per hand @p h — the pointer: aim and roll, hover, the trigger's press /
    /// hold / release, the controller's glyph and its ray appended to @p lines.
    void vrButtons(VrState& vr, const VrInput& input);
    void vrLocomotion(VrState& vr, const VrInput& input, float dt, int64_t time);
    void vrHand(VrState& vr, const VrInput& input, int h, float dt, std::vector<PointerLine>& lines);
    /// The dynamic splat scale: after a rendered VR frame, moves the eyes' photo layer scale with
    /// the GPU's time (see VrState in vulkanwindow_vr.cpp).
    void adaptVrSplatScale(VrState& vr, int64_t period, int64_t displayTime);
    /// Ends a controller-driven IK drag (as the mouse's release would), if one is in flight.
    void endVrDrag();
    /// The IK drag has ended by OTHER means than the controller's trigger (abortIkDrag,
    /// finishIkSettle: a press at the desktop, an import, File → New, Delete): no hand is
    /// carrying one any more. Without this the hand's ray went on drawn as "carrying", and the
    /// next drag anyone began — the mouse's — was steered by that hand and ended by its trigger.
    void forgetVrDrag();

    // VrState is complete only in vulkanwindow_vr.cpp (it holds the OpenXR session and the wait
    // thread); the deleter is defined there too, so the other TUs of this class can hold the
    // pointer without knowing the type.
    struct VrStateDeleter {
        void operator()(VrState* state) const;
    };
    std::unique_ptr<VrState, VrStateDeleter> m_vr; // null = VR Mode off
    OpenXrSystem*            m_xr = nullptr;   // borrowed (ViewportWidget); null = no headset
    uint64_t                 m_vrGeneration = 0; // ++ per start/stop: stale queued frames are ignored

    // =========================================================================================
    // The Rendered viewport mode (vulkanwindow_traced.cpp)
    // =========================================================================================

    /// Whether the shade mode chosen is the path-traced one.
    bool tracedModeWanted() const;
    /// Starts or stops the mode's engine to match the shade mode (after every change of it, and
    /// once the renderer exists).
    void syncTracedMode();
    void startTraced();
    /// Ends the mode's render and frees its engine; with a non-empty @p error the shade mode
    /// goes back to PBR Shaded and tracedModeFailed says why.
    void stopTraced(const QString& error);
    /// Once per rendered frame and thirty times a second: tells the engine what changed (the
    /// camera, the lighting, or the whole scene), takes its picture, and decides whether the
    /// viewport shows it or the rasterized shading. See the file comment.
    void tracedTick();
    // … and its steps, in the order tracedTick takes them (each works on m_traced). One that may
    // STOP the mode (stopTraced frees m_traced) is the tick's last: tracedPollEngine says so by
    // returning false; tracedStartFirst and tracedSendScene end the tick whatever they did.
    struct TracedNow; // what the live scene is at one tick (its signatures): complete only in vulkanwindow_traced.cpp
    void tracedReadNow(const QSize& pixels, TracedNow& now);    ///< What the scene, the lighting and the camera are now.
    void tracedStartFirst(const TracedNow& now, bool busy);     ///< The engine's first description (the render starts).
    bool tracedPollEngine();                                    ///< The engine's status; false = it failed and the mode stopped.
    void tracedReleaseHeld();                                   ///< Lets go of the descriptions the engine no longer reads.
    void tracedSendScene(const TracedNow& now, bool busy);      ///< A changed scene, sent once it has stood still.
    void tracedSendLightingOrCamera(const TracedNow& now);      ///< A changed lighting, else a changed camera.
    bool tracedTakePicture(const TracedNow& now);               ///< Copies a new picture out and shows it; whether it is of the scene as sent.
    void tracedReportLatency(bool sceneShown);                  ///< POSESTUDIO_TRACED_TRACE's two lines.
    void tracedAnnounceProgress(bool sceneShown);               ///< The status line: updating / n of m samples / done.
    void tracedShow(bool shown);                                ///< The traced picture, or the rasterized shading.
    void tracedAnnounce(const QString& text);                   ///< The status line, announced when it changes.
    /// A final render started or ended (RenderSession::activity): this mode's render pauses.
    void onRenderActivity(int running);
    bool scriptTracedMetric(const QString& name, double& value) const; ///< `traced.<on|shown|done|sample|samples|updates|scenes|lightings|held|width|height>`.
    struct TracedState; // complete only in vulkanwindow_traced.cpp
    struct TracedStateDeleter {
        void operator()(TracedState* state) const;
    };
    std::unique_ptr<TracedState, TracedStateDeleter> m_traced; // null = the mode is off
};

} // namespace pose

#endif // VULKANWINDOW_H
