// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file viewportwidget.h
 * @brief The 3D viewport as a plain QWidget — the ONLY thing the rest of the app touches.
 *
 * Owns the application's QVulkanInstance and embeds a VulkanWindow via
 * QWidget::createWindowContainer(), so callers (e.g. main.cpp) can drop it into a
 * layout like any other widget and stay completely unaware of Vulkan. If the Vulkan
 * instance can't be created (no driver / no GPU), it degrades to an inline message
 * rather than taking the whole app down.
 *
 * It is also the SOLE wiring point between the window and the floating control strip
 * (ViewportStrip): the strip emits what the user picked, the window reports the state it is in,
 * and neither knows the other — every facade method here forwards to the window, and every
 * strip signal lands on one of those facade methods, so the menus, the keys and the strip all
 * take the same path.
 */

#ifndef VIEWPORTWIDGET_H
#define VIEWPORTWIDGET_H

#include "scene/camera.h" // AxisView (the View menu's camera entries)
#include "scene/materialparams.h" // MaterialEdit (the Materials tab's edits of the selected materials)
#include "scene/scenelight.h" // SceneLight, LightKind (the Lights tab)
#include "scene/scenecamera.h" // SceneCamera (the Properties tab's camera page)
#include "scene/sceneoutline.h" // OutlineView and its parts (the Scene panel)
#include "renderwindowrequest.h" // what the Render window is wanted for (renderWindowRequested)
#include "viewpreset.h" // ViewPreset, ViewChoice (the views)

#include <QImage>
#include <QPointF>
#include <QStringList>
#include <QWidget>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

class QColor;
class QVulkanInstance;
class QShowEvent;
class QHideEvent;
class QResizeEvent;
class QMoveEvent;

namespace pose {

class OpenXrSystem;
class RenderSceneHolder; // a scene frozen for a render engine (render/renderscene.h)
class ViewportStrip;
class VulkanWindow;
struct JointTransform;
struct ObjectDimensions;
enum class MaterialMap;
struct DecodedImage;
struct MaterialOverlay;
struct MaterialParams;
struct MaterialSaveReport;
struct MaterialView;
struct OverlayImage;
enum class OverlayImageKind;
class JointModalInput;
struct LightingSettings;
struct ToonSettings;
struct PostSettings;
struct CartoonPicture; // a Cartoon render's pixels (render/renderscene.h)

/**
 * @class ViewportWidget
 * @brief Self-contained 3D viewport widget backed by Vulkan.
 */
class ViewportWidget : public QWidget {
    Q_OBJECT

public:
    explicit ViewportWidget(QWidget* parent = nullptr);
    ~ViewportWidget() override; // out-of-line: completes unique_ptr<QVulkanInstance>

    /// Imports an OBJ file into the 3D scene. No-op if the viewport degraded to the
    /// Vulkan-unavailable message (no window to load into).
    void importObj(const QString& path);

    /// Imports a native figure file (`.duf`/`.dsf`) into the 3D scene. No-op if the viewport
    /// degraded to the Vulkan-unavailable message.
    void importFigure(const QString& path);

    /// Imports a Gaussian splat scene (`.ply` / `.splat` / `.spz`) into the 3D scene as a static model.
    void importSplat(const QString& path);

    /// Whether the scene holds a posable figure (gates the pose save/load menu actions).
    bool hasPosableFigure() const;
    /// Saves / loads the posed figure's joint rotations to/from @p path. Returns false on failure
    /// (no figure, degraded viewport, or unreadable/unwritable file).
    bool savePose(const QString& path);
    bool loadPose(const QString& path);

    /// Saves the whole scene to @p path as a .pss project file (File → Save / Save As). False on
    /// failure (no renderer, the file can't be written, or the scene was refused as a document:
    /// @p reason, optional, then says why — empty for the other two).
    bool saveProjectFile(const QString& path, QString* reason = nullptr);
    /// Loads a .pss project (File → Open): atomic — the scene is only touched once the whole
    /// document has parsed and every figure's source exists. @p recovered maps a missing source
    /// to its re-pointed replacement (link recovery). Returns 0 on success, 1 when sources are
    /// still missing (@p missing receives them), -1 on failure with a human-readable @p error.
    int loadProjectFile(const QString& path, const std::map<std::string, std::string>& recovered,
                        std::vector<std::string>& missing, std::string& error);
    /// True while the viewport has a window whose renderer is not built yet (it is built on the
    /// first expose): loadProjectFile cannot load until it is, and a project opened at startup
    /// asks this to know that trying again a moment later will help. False once the renderer
    /// exists — and for a degraded viewport (no Vulkan), where no retry helps.
    bool awaitingRenderer() const;
    /// The .pss document this viewport last saved/opened ("" = unsaved) and whether the scene has
    /// changed since (the close prompt and Save's no-op hint read it).
    QString projectPath() const;
    void setProjectPath(const QString& path);
    bool isProjectDirty() const;
    void setProjectClean();
    /// Marks the scene as having unsaved changes (a scene restored across a restart is unsaved
    /// work again — DocumentActions::openAtStartup).
    void markProjectDirty();
    /// Sets the viewport shade mode by index into the picker's table (scene/shademode.h, whose
    /// order is the picker's). No-op if the viewport degraded.
    void setShadeMode(int mode);

    /// Deletes the selected (outlined) object — Edit → Delete; the viewport's own Delete key
    /// handling reaches the same place. No-op without a selection or if the viewport degraded.
    void deleteSelectedObject();

    /// Resets the scene to a fresh launch (File → New, and the base of Open): models, camera,
    /// lighting / HDRI, light objects, cartoon settings, shade mode, skeleton and history back to
    /// startup defaults — and the side tabs told (lightingRestored, environmentRestored,
    /// toonRestored, lightsChanged). No-op if the viewport degraded.
    void resetToEmptyScene();

    /// Pose utilities (Edit menu), all undoable pose edits on the active figure; no-ops without
    /// a figure/selection or if the viewport degraded. "Limb" = the selected joint and
    /// everything below it; Mirror Pose swaps the body's sides, Mirror Limb copies the selected
    /// limb, mirrored, onto the other side.
    void resetSelectedJoint();
    void resetSelectedLimb();
    void resetPose();
    void mirrorPose();
    void mirrorSelectedLimb();

    /// The joint page's view of the selected joint (the Properties tab) — its name and its three dials (Bend
    /// Forward, Bend Sideways, Twist: see VulkanWindow::jointTransform) — and the dial edit, one
    /// undo entry per begin..end however many values are set between. Invalid / no-ops if the
    /// viewport degraded; begin is false while a viewport drag owns the pose.
    JointTransform jointTransform() const;
    bool beginJointTransformEdit();
    void setJointTransformDial(int dial, double value, bool absolute = false); ///< See VulkanWindow::setJointTransformDial.
    void endJointTransformEdit();
    void setFigurePosition(int axis, double cm); ///< The Figure group: see VulkanWindow::setFigurePosition.
    void setFigureRotation(int axis, double degrees);
    void setFigureScale(int axis, double pct); ///< A static model's Scale rows (percent; axis -1 = all three).
    ObjectDimensions objectDimensions() const;   ///< The Dimensions group: see VulkanWindow::objectDimensions.
    void setObjectSize(int axis, double metres); ///< A static model's size on one axis (its scale there).
    /// THE MATERIALS TAB's side of the selected object (VulkanWindow::materialView): its
    /// materials, which are selected, and the active one's values; the selection (one, or
    /// several with the active one first); and the material edit, made on EVERY selected
    /// material (MaterialEdit) or on materials @p zones — one undo entry per begin..end however
    /// many values are set between. Invalid / no-ops if the viewport degraded.
    MaterialView materialView() const;
    void setMaterialZone(int zone);
    void setMaterialZones(const std::vector<int>& zones, int active);
    bool beginMaterialEdit();
    void editSelectedMaterials(const MaterialEdit& edit);
    void editMaterials(const std::vector<int>& zones, const MaterialEdit& edit);
    void endMaterialEdit();
    void resetSelectedMaterial(bool allZones);
    /// Texture slot @p map of every selected material: an image file's path, "" to clear it, or
    /// kImportedTexture for each one's imported map back (VulkanWindow::setMaterialTexture; one
    /// undo entry). False when the file could not be read.
    bool setMaterialTexture(MaterialMap map, const QString& source);
    /// The selected zone's image in slot @p map (VulkanWindow::materialSlotImage), for the tab's
    /// thumbnails; null without one.
    std::shared_ptr<const DecodedImage> materialSlotImage(MaterialMap map, int* channel = nullptr) const;
    /// A SAVED MATERIAL (VulkanWindow's methods of the same names; scene/materialfile.h): the
    /// selected zone's material written to a `.psm` file; that material pictured on a ball,
    /// @p size pixels square on a transparent background (it may take a moment: a render engine
    /// traces it where there is one); and a saved material put on the selected zone, one undo
    /// entry.
    bool   saveMaterialFile(const QString& path, bool copyTextures, QString* error = nullptr, MaterialSaveReport* report = nullptr);
    QImage renderMaterialIcon(int size, QString* renderer = nullptr);
    bool   applyMaterialFile(const QString& path, QString* error = nullptr, int* missingMaps = nullptr, int* relocatedMaps = nullptr,
                             const QString& material = QString(), QStringList* notes = nullptr);
    /// The materials a file holds: a MaterialX document's, by name (VulkanWindow::materialNamesIn).
    QStringList materialNamesIn(const QString& path, QString* error = nullptr) const;

    /// THE LIGHTS TAB's side of the scene's light objects (scene/scenelight.h; VulkanWindow's
    /// methods of the same names): the list and the selected light, adding and removing (one
    /// undo entry each), and the light edit — one undo entry per begin..end however many values
    /// are set between. Empty / no-ops if the viewport degraded. lightsChanged says when to
    /// re-read.
    std::vector<SceneLight> lights() const;
    int                     selectedLight() const;
    void                    selectLight(int index);
    int                     addLight(LightKind kind);
    void                    removeLight(int index);
    bool                    beginLightEdit();
    void                    setLight(int index, const SceneLight& light);
    void                    endLightEdit();
    void                    aimLightAtSubject(int index);

    /// THE CAMERA TAB's side of the scene cameras (scene/scenecamera.h; VulkanWindow's methods
    /// of the same names): the list, the camera the tab shows and the one the viewport looks
    /// through (-1: none), adding and removing (one undo entry each), and the camera edit — one
    /// undo entry per begin..end however many values are set between. Empty / no-ops if the
    /// viewport degraded. camerasChanged says when to re-read.
    std::vector<SceneCamera> cameras() const;
    int                      shownCamera() const;
    void                     showCamera(int index);
    int                      viewCamera() const;
    /// Whether the scene has a light of its own besides the environment (a key light above 0, a
    /// light object switched on): what a headlamp in the Automatic mode reads (scene/headlamp.h).
    bool                     sceneHasOwnLight() const;
    int                      addCamera();
    /// THE CREATE MENU's made objects (VulkanWindow::createPrimitive / createNull): a primitive
    /// of @p kind (scene/primitives.h: PrimitiveKind as an int) or a null, made, selected, and
    /// its index returned (-1 where nothing was made).
    int                      createPrimitive(int kind);
    int                      createNull();
    void                     removeCamera(int index);
    bool                     beginCameraEdit();
    void                     setCamera(int index, const SceneCamera& camera);
    void                     endCameraEdit();
    void                     aimCameraAtSubject(int index);

    /// THE SCENE PANEL's side of the scene outline (scene/sceneoutline.h; VulkanWindow's methods
    /// of the same names): the tree as it stands and what is selected, a figure's bones, a row
    /// selected, and the edits — a collection added, a row renamed, a collection removed, a
    /// visibility switch set, the rows put where a drag left them, a row's object deleted —
    /// each one undo entry. Empty / no-ops if the viewport degraded. sceneOutlineChanged says
    /// when to re-read.
    OutlineView              outlineView();
    OutlineSelection         selectedOutlineItem() const; ///< outlineView's selection alone (the Properties tab's)
    std::vector<OutlineBone> outlineBones(int model) const;
    void                     selectOutlineItem(OutlineKind kind, int id, int bone = -1);
    void                     selectOutlineBones(int model, int primary, const std::vector<int>& others);
    void                     clearOutlineSelection();
    int                      addOutlineCollection();
    void                     renameOutlineItem(OutlineKind kind, int id, const QString& name);
    void                     removeOutlineCollection(int id);
    void                     setOutlineHidden(OutlineKind kind, int id, bool forRender, bool hidden);
    void                     setOutlineHiddenOf(const std::vector<OutlineRef>& rows, bool forRender, bool hidden);
    void                     setOutlineSwitchOf(const std::vector<OutlineRef>& rows, OutlineSwitch which, bool off);
    void                     arrangeOutline(const std::vector<OutlinePlacement>& placements);
    void                     deleteOutlineItem(OutlineKind kind, int id);
    void                     deleteOutlineItems(const std::vector<OutlineRef>& rows);
    /// Looks through scene camera @p index (the View list's entry for it).
    void                     lookThroughCamera(int index);
    void                     setCameraKeepAimed(int index, bool on);
    void                     focusCameraOnSubject(int index);

    /// The scene as the viewport shows it, frozen for a render engine (VulkanWindow::
    /// captureRenderScene; render/renderscene.h) — what the Render window renders. Null while the
    /// viewport has no renderer.
    std::shared_ptr<RenderSceneHolder> captureRenderScene();
    /// THE OVERLAYS (materialoverlay.h): the selected zone's overlay stack replaced — on every
    /// zone painted on its color map — and composited into the maps (VulkanWindow::
    /// setMaterialOverlays; one undo entry, or the open edit's); and an overlay image file
    /// decoded and cropped, for the tab's thumbnails (null when it cannot be read).
    bool setMaterialOverlays(const std::vector<MaterialOverlay>& overlays);
    std::shared_ptr<const OverlayImage> overlayImage(const QString& path, OverlayImageKind kind);
    /// The B / S / T key, wherever the keyboard focus is (the Edit menu's actions carry the keys
    /// application-wide): the joint mouse mode on dial @p kind (0/1/2 = Bend / Side-Side /
    /// Twist) of the selected joint — on, off again, or switched to it
    /// (VulkanWindow::toggleJointModal). While it is on, the mouse and Esc / Enter are the
    /// mode's anywhere in the application (JointModalInput).
    void toggleJointModal(int kind);

    /// THE VIEWS (VulkanWindow's methods of the same names; viewpreset.h): the viewport looks
    /// through Perspective, one of the six flat views or a scene camera, and each view remembers
    /// where it stands. selectView enters one (@p camera: the scene camera's index for
    /// ViewPreset::Camera); resetView is the strip's HOME button — the CURRENT view back to its
    /// default position. No-ops if the viewport degraded.
    void       selectView(ViewPreset view, int camera = -1);
    void       resetView();
    ViewChoice currentView() const;

    /// The views in Blender's numpad convention. The View menu's QActions carry the keys
    /// APP-WIDE (1/3/7 + Ctrl for the opposite side, 9 = flip, 5 = Perspective, Ctrl+5 = Home,
    /// "." = frame selected, number row and keypad alike); the window handles the same keys
    /// itself only as the fallback for a platform that hands the native window the key first.
    /// No-ops if the viewport degraded.
    void setAxisView(AxisView view);
    void flipView();
    void frameSelected();

    /// Drops the posable figure onto the ground plane (the strip's Ground button): moves it so
    /// the current pose's lowest point rests at y = 0 — or, with a static model selected (an OBJ,
    /// a Gaussian splat scene), sets THAT on the floor. No-op if the viewport degraded.
    void groundFigure();
    /// The Soft Body Physics tab's settings changed: every figure re-posed with them.
    void applySoftBodySettings();

    /// Preferences → Selection: the outline around the selected object / the highlight on the
    /// part a selected joint moves, drawn in @p color (as the screen shows it) at @p opacity
    /// (0 = not drawn, 1 = the color in full) from the next frame on. Nothing is stored here —
    /// the page stores (core/selectionsettings.h), main.cpp hands over the stored values at
    /// startup. No-op if the viewport degraded.
    void setSelectionOutline(const QColor& color, double opacity);
    void setJointHighlight(const QColor& color, double opacity);
    /// ... and THE HOVER HIGHLIGHT: the faint tint on the part whose joint a click at the pointer
    /// would select (an opacity of 0 switches the hover off altogether: nothing is picked for it).
    void setJointHover(const QColor& color, double opacity);

    /// Toggles the skeleton overlay (the joint→parent bone lines drawn over the figure). Off by
    /// default — joints are grabbed directly on the figure — but joints stay clickable either way.
    /// Driven by the strip's Skeleton button and the View menu (kept in sync via the
    /// skeletonVisibilityChanged signal). No-op if the viewport degraded.
    void setShowSkeleton(bool on);
    bool showSkeleton() const;

    /// Loads @p hdrPath as the lighting environment (re-bakes the IBL). No-op if the viewport degraded.
    void setEnvironment(const QString& hdrPath);
    /// Applies the live lighting/exposure dials (Environment panel). No-op if the viewport degraded.
    void setLightingSettings(const LightingSettings& settings);

    /// Undo/redo the last committed viewport edit — pose changes, the Environment tab's lighting
    /// gestures, material edits, the light objects' edits and the Cartoon tab's settings share
    /// one chronological stack.
    /// Driven by Edit → Undo/Redo (whose shortcuts make Ctrl+Z/Ctrl+Y work app-wide) and the
    /// viewport's own key handling. No-op if degraded.
    void undo();
    void redo();

    /// Registers the pre-edit dial state of a committed Environment-panel gesture on the undo
    /// stack (see VulkanWindow::registerLightingUndo) — with the image backdrop's picture as it
    /// was before the gesture. No-op if the viewport degraded.
    void registerLightingUndo(const LightingSettings& preEdit, const QString& preEditBackdrop);

    /// THE IMAGE BACKDROP's picture (VulkanWindow::setBackdropImage): shown behind the scene
    /// while the backdrop's mode is Image. "" = none. Registers no undo itself.
    void    setBackdropImage(const QString& path);
    QString backdropImage() const;

    /// THE CARTOON RENDERER (scene/toonsettings.h; the Cartoon tab): its settings as they stand,
    /// set live, and a committed gesture's undo entry (VulkanWindow::setToonSettings /
    /// registerToonUndo). No-ops if the viewport degraded (the settings then read as defaults).
    ToonSettings toonSettings() const;
    void         setToonSettings(const ToonSettings& settings);
    void         registerToonUndo(const ToonSettings& preEdit);
    /// THE POST PROCESSING (scene/postsettings.h; the Render window's Post Processing tab): the
    /// lens effects, bloom and film grain as they stand, set live, and a committed gesture's undo
    /// entry (VulkanWindow::setPostSettings / registerPostUndo). No-ops if the viewport degraded
    /// (the settings then read as defaults).
    PostSettings postSettings() const;
    void         setPostSettings(const PostSettings& settings);
    void         registerPostUndo(const PostSettings& preEdit);
    /// A Cartoon render of the scene (VulkanWindow::renderCartoon): the Render window's Cartoon
    /// engine. False with @p error when it cannot be made.
    bool renderCartoon(int width, int height, bool transparent, CartoonPicture& out, QString* error = nullptr);
    /// The cartoon maps a Cartoon render still lacks; with @p start they are put in the making in
    /// the background (VulkanWindow::cartoonMapsForRender). 0 if the viewport degraded.
    int cartoonMapsForRender(bool start);
    /// The viewport's pixel size (a render's "Viewport Size").
    QSize viewportPixelSize() const;
    /// What a render of the scene would show, as a number (VulkanWindow::renderStamp): the Render
    /// window greys its Render button while it is what it was when the picture shown was rendered.
    /// 0 while the viewport has no renderer.
    std::uint64_t renderStamp(bool cartoon);

    /// VR Mode (View → VR Mode): the scene in the headset found at startup, live, with the window
    /// mirroring the headset's left eye. Returns whether VR is on afterwards; a start that fails
    /// explains itself through vrError. Whether it CAN start is VrSettings::ready() — the shell
    /// consults that before calling, so a headset-less launch gets the explanation instead.
    /// No-op if the viewport degraded.
    bool setVrMode(bool on);
    bool vrModeActive() const;
    /// Puts the user back in front of the figure, facing it (View → Recenter VR View).
    void recenterVr();

signals:
    /// The Preferences dialog is wanted on that tab — the strip's Selection button, and the
    /// scripted test's `prefs <tab>` (the shell opens it — MenuManager::openPreferencesDialog).
    void preferencesRequested(const QString& tab);
    /// The scripted test's `asset` command, for the library browser (VulkanWindow's signal).
    void libraryOperationRequested(const QStringList& words);
    /// The Render window is wanted, for @p how (renderwindowrequest.h: shown, a render begun,
    /// opened quietly, closed) — the strip's Render button, and the scripted test's `renderwindow
    /// [start|show|close]` (the shell does it — MenuManager::requestRenderWindow).
    void renderWindowRequested(int how);
    /// Re-emitted from the viewport when VR Mode starts or ends (by the user or because the
    /// headset session was lost); the View menu's checkable entry follows it.
    void vrModeChanged(bool on);
    /// The strip's VR button or its view picker's VR Mode entry asked to enter (@p on) or leave
    /// VR Mode. The shell handles it exactly as the View menu's entry — including the explanation
    /// when VR cannot start — so every way in takes one path.
    void vrModeRequested(bool on);
    /// Re-emitted from the viewport with a user-readable message when VR Mode could not start or
    /// was ended by the runtime. The shell shows it.
    void vrError(const QString& message);
    /// Re-emitted from the viewport when the lighting dials were set by something other than the
    /// Environment panel — undo / redo, a scene reset (File → New), a project opened, an HDRI
    /// pick's auto-aim — so the panel can sync its widgets. The settings are already applied
    /// renderer-side.
    void lightingRestored(const LightingSettings& settings);
    /// Re-emitted from the viewport when the cartoon renderer's settings were set by something
    /// other than the Cartoon tab (undo / redo, a project opened, File → New, a script).
    void toonRestored(const ToonSettings& settings);
    /// Re-emitted from the viewport when the post processing was set by something other than its
    /// tab (undo / redo, a project opened, File → New, a script).
    void postRestored(const PostSettings& settings);
    /// Emitted whenever the skeleton overlay's visibility changes (from the strip's Skeleton
    /// button or the View menu, or because a scene reset — File → New, File → Open — turned it
    /// off), so the two controls stay in sync. The renderer state is already updated by the time
    /// this fires.
    void skeletonVisibilityChanged(bool visible);
    /// Re-emitted from the viewport when the selected joint's transform changed — another joint
    /// selected, or its pose moved by any means (VulkanWindow::jointTransformChanged). The
    /// Properties tab's joint page re-reads jointTransform() on it.
    void jointTransformChanged();
    /// Emitted when what materialView() shows has changed — another object or zone selected, a
    /// material edited by any means (VulkanWindow::materialViewChanged). The Materials tab
    /// re-reads materialView() on it.
    void materialViewChanged();
    /// The light objects or the selected light changed by any means (VulkanWindow::lightsChanged).
    /// The Lights tab re-reads lights() / selectedLight() on it.
    void lightsChanged();
    /// The scene cameras, the camera selected or the camera looked through changed by any
    /// means (VulkanWindow::camerasChanged). The Properties tab re-reads on it.
    void camerasChanged();
    /// What outlineView() returns — the tree or the selection — changed by any means
    /// (VulkanWindow::sceneOutlineChanged). The Scene panel re-reads on it.
    void sceneOutlineChanged();
    /// Re-emitted from the viewport when the .pss document's state changes (path adopted, dirty
    /// flag transitioned), so the main window can keep its title in sync. The window-title update
    /// listens to this; the state itself is read back through projectPath() / isProjectDirty().
    void documentChanged();
    /// Re-emitted from the viewport when the window itself put a panorama up — a scene reset
    /// (File → New) or a loaded project (File → Open): the environment now in use ("" = the
    /// procedural studio), for the Environment tab's HDRI caption (VulkanWindow::environmentRestored).
    void environmentRestored(const QString& path);
    /// Re-emitted from the viewport when the window changed the image backdrop's picture — an
    /// undo, a scene reset, a loaded project (VulkanWindow::backdropImageRestored).
    void backdropImageRestored(const QString& path);
    /// The backdrop's picture could not be read (VulkanWindow::backdropImageFailed).
    void backdropImageFailed(const QString& path, const QString& why);

protected:
    // The control strip is a *top-level* window floating over the native viewport (a child widget
    // would be composited behind it), so it has to be re-anchored as the viewport moves/resizes.
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /// Builds the strip and wires it to the window — the one place the two meet.
    void createStrip();
    /// Glues the strip to the container's top-right corner (no-op while hidden / degraded).
    void anchorStrip();

    // The scripted in-app test's hooks (viewportwidget_testhooks.cpp; POSESTUDIO_IK_SCRIPT): what a
    // script asks of the application AROUND the viewport arrives as the window's signals and is
    // answered here. connectScriptHooks wires them, and is called only when a script runs.
    void     connectScriptHooks();
    QWidget* findTestWidget(const QString& id, int index) const; ///< The index-th widget whose `testId` property is @p id.
    void     scriptResizeWindow(int width, int height);          ///< `windowsize`
    void     scriptUiShot(const QString& path);                  ///< `uishot`
    void     scriptUiAction(const QString& verb, const QString& id, int index, double value, const QString& text); ///< `ui`
    void     scriptUiQuery(const QString& what, const QString& id, int index, double* value, bool* ok); ///< `uicount.` and its like
    void     scriptAppInput(const QString& what, const QPointF& delta, int steps);                       ///< `app`
    /// Applies @p f to the window — the body of every facade forwarder. No-op when the viewport
    /// degraded (no window).
    template <class F>
    void withWindow(F&& f) {
        if (m_window) {
            f(*m_window);
        }
    }

    std::unique_ptr<OpenXrSystem>    m_xr;                     // the headset found at startup (VR enabled in Preferences); null = none
    std::unique_ptr<QVulkanInstance> m_instance;               // owns the VkInstance
    VulkanWindow*                    m_window = nullptr;        // owned by m_container
    JointModalInput*                 m_modalInput = nullptr;    // the joint mouse mode's app-wide input (a child)
    QPointF                          m_scriptCursor;            // the scripted test's `app` cursor, global
    QWidget*                         m_container = nullptr;     // the createWindowContainer wrapper
    ViewportStrip*                   m_strip = nullptr;         // the floating top-right control strip
};

} // namespace pose

#endif // VIEWPORTWIDGET_H
