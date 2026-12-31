// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file scene.h
 * @brief Owns the scene's shared GPU plumbing (ScenePipelines), its passes (shadow, outline,
 *        line overlay), the lighting environment, and the list of imported models. The mesh
 *        analogue of Grid.
 *
 * Kept self-contained so VulkanRenderer doesn't accumulate per-feature pipeline/descriptor code:
 * the renderer just constructs a Scene, forwards imports to addModel() / addSplatModel(), and
 * calls the record entry points in order each frame — recordShadowPass() and recordOutlinePass()
 * before the scene pass; record() inside it (before the transparent grid) and
 * recordLineOverlay() after the grid, or, in the Rendered mode, whose surfaces are the
 * path-traced picture, recordOverlays() alone; recordSplatOccluders()
 * last in the scene pass where a splat scene needs the see-through meshes' depth; and
 * recordSplats() in the photo pass after it. The posing API is a set of thin forwarders to the
 * ACTIVE figure; the heavy lifting lives in Model/Armature. Qt-free (Vulkan + std + GLM).
 *
 * The class is four translation units: scene.cpp (construction, the models, the lights, what is
 * selected, the record sequence — the only one that records commands), scenepicking.cpp (the
 * CPU picks: a light, a model, a figure's joint, and the selection a joint pick makes),
 * sceneposing.cpp (the posing forwarders) and scenematerials.cpp (the Materials tab's side).
 */

#ifndef SCENE_H
#define SCENE_H

#include "environment.h"
#include "lightingsettings.h"
#include "selectionstyle.h"
#include "shademode.h"
#include "toonmap.h"      // ToonMapOptions, ToonMapOf (the cartoon maps)
#include "toonsettings.h" // ToonSettings (the cartoon renderer)
#include "armaturetypes.h" // IkScope (the Armature itself is only named here: scene.cpp and its siblings include armature.h)
#include "foldcontact.h" // foldcontact::Report (foldOverlap)
#include "jointtransform.h"
#include "lineoverlay.h" // PointerLine (setVrPointerLines)
#include "scenelight.h"
#include "headlamp.h"   // Headlamp (the camera's own light)
#include "materialparams.h" // MaterialView / MaterialParams (the Materials tab)

#include <glm/glm.hpp>

#include <cstdint>
#include <vulkan/vulkan.h>

#include <memory>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace pose {

class Camera;
class IblMaps;
class LineOverlay;
class Mesh;
class Armature;
class Model;
struct ModelOcclusionBake; // a fitted hair's occlusion bake (model.h)
struct JointDialSweep; // armature.h (selectedJointDialSweep)
class OutlineMask;
class OutlinePass;
class ScenePipelines;
class ShadowPass;
class VulkanContext;
struct DecodedImage;
struct ModelData;
struct Ray;
struct SplatData;

/**
 * @class Scene
 * @brief The collection of imported meshes plus the machinery to draw them lit.
 */
class Scene {
public:
    /// @param outlineMaskPass The selection-outline mask's render pass (OutlineMask; the renderer
    ///                        owns the screen-sized target) — the silhouette pipeline builds
    ///                        against it, reusing shadow.vert with @p outlineMaskFragSpirv.
    /// @param photoPass       The HDR target's PHOTO pass (hdrtarget.h), single-sample — the
    ///                        Gaussian splat pipeline builds against it; recordSplats runs in it.
    Scene(VulkanContext& context, VkRenderPass renderPass, VkRenderPass outlineMaskPass, VkRenderPass photoPass,
          const std::vector<char>& vertSpirv, const std::vector<char>& fragSpirv,
          const std::vector<char>& skeletonVertSpirv, const std::vector<char>& skeletonFragSpirv,
          const std::vector<char>& shadowVertSpirv, const std::vector<char>& shadowFragSpirv,
          const std::vector<char>& backgroundVertSpirv,
          const std::vector<char>& backgroundFragSpirv,
          const std::vector<char>& outlineMaskFragSpirv,
          const std::vector<char>& splatVertSpirv, const std::vector<char>& splatFragSpirv,
          const std::vector<char>& splatMaskFragSpirv);
    ~Scene();

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    /// Uploads CPU geometry to the GPU and adds it to the scene. The new model is NOT selected:
    /// the selection stays as it was (a figure imported into a scene without one is the posing
    /// target all the same — activeFigureIndex). Call from the GUI thread between frames (the
    /// upload blocks briefly on its own one-time submit; it touches no in-flight state).
    /// Returns FALSE, the scene unchanged, for data with nothing to draw (no mesh that has a
    /// triangle): such a model could be neither picked nor deleted. The caller reports it.
    /// @p attachTo, where it names a figure of the scene, makes the new model ATTACHED to her (a
    /// hair fitted onto her: Model::attachedTo) — a model of its own, selected, picked and edited
    /// as one, whose skeleton follows hers and whose hair moves with her soft body.
    bool addModel(const ModelData& data, int attachTo = -1);
    /// Adds a Gaussian splat scene (splatcloud.h) as a static model at @p transform (the import
    /// service turns the capture's y-down frame over). Not selected either.
    void addSplatModel(const SplatData& data, const glm::mat4& transform);
    /// Adds a NULL (Model::NullObject: a place with nothing to draw) at the origin, last.
    void addNullModel();

    // --- Object selection (the outlined model) ---
    /// The selected model's index, or -1 when nothing is selected. The selection is what the
    /// viewport outlines; clicking a figure's joint selects that figure (setActiveFigure), a
    /// plain click on a model selects it (pickModel), a click on empty space clears it.
    int selectedModelIndex() const;
    /// Selects model @p index (-1 or out of range = clear). Selecting a figure also makes it the
    /// active (posing-target) figure; the previously selected figure's joint selection is
    /// cleared, so nothing posing-related lingers on an unselected model.
    void setSelectedModel(int index);

    /// Uploads a CPU-baked environment (SH irradiance + prefiltered specular; see bakeEnvironment) and
    /// points the IBL descriptor set at it. Waits for the GPU to idle first, since it swaps the maps the
    /// mesh pipeline samples. The heavy CPU bake is done by the caller (off the render thread for
    /// interactive HDRI switches); this does only the fast GPU work.
    void applyBakedEnvironment(const BakedEnvironment& baked);

    /// How a selected joint's flesh is tinted (selectionstyle.h; the outline half of the style
    /// is the composite's): read into the camera block at the next frame.
    void                   setSelectionStyle(const SelectionStyle& style) { m_selectionStyle = style; }
    /// Live lighting/exposure controls (the Environment panel drives these). All shader-side, so this
    /// is just a cached value read into the next frame's UBO — no re-bake.
    void                   setLightingSettings(const LightingSettings& settings) { m_lighting = settings; }
    const LightingSettings& lightingSettings() const { return m_lighting; }
    /// THE CARTOON RENDERER's settings (toonsettings.h; the Cartoon tab drives them): read into
    /// the next frame's camera block, and by the renderer for the line passes.
    void                setToonSettings(const ToonSettings& settings) { m_toon = settings; }
    const ToonSettings& toonSettings() const { return m_toon; }
    /// Whether the current shade mode is the cartoon renderer's (its surface is mesh.frag's
    /// cartoon mode): the renderer then runs the line passes and, with a Glow, the bloom.
    bool isCartoon() const { return shadeModeSpec().fragMode == kFragModeToon && shadeModeSpec().fill == FillKind::Shaded; }
    /// A CLEAN FRAME is a picture, not the viewport: recordLineOverlay() then draws nothing
    /// (skeleton, pins, light markers, the floor line) and record() no selected-joint tint. Set around an
    /// offscreen render (VulkanRenderer::renderCartoon) and cleared after it.
    void setCleanFrame(bool clean) { m_cleanFrame = clean; }
    /// THE PANORAMA BACKDROP HELD BACK (the PBR mode's Environment and Dome modes): record() then
    /// draws no backdrop, whatever the mode says — a transparent picture is the scene over nothing
    /// (VulkanRenderer::recordScenePasses sets it around a pass with a clear of its own).
    void setEnvironmentBackdropHeld(bool held) { m_environmentBackdropHeld = held; }

    /// THE HEADLAMP (headlamp.h): the light the camera looked through carries — lit or not, and
    /// how — as the window worked it out (VulkanWindow::pushHeadlamp). Read into the next
    /// frame's camera block: in the PBR mode the first light of the light loop, in the Cartoon
    /// Shaded mode with its cel switch the light the tones are cut from (writeCameraUbo).
    void            setHeadlamp(const Headlamp& headlamp) { m_headlamp = headlamp; }
    const Headlamp& headlamp() const { return m_headlamp; }
    /// No headlamp while held (a headset's eyes: VulkanRenderer::drawVrFrame), whatever it says.
    void setHeadlampHeld(bool held) { m_headlampHeld = held; }
    /// Which of an object's two visibility switches the passes read (the Scene panel's eye and
    /// its render switch: sceneoutline.h): the viewport's (false, the standing state) or a
    /// render's — set for the length of a picture the viewport's own passes draw FOR a render
    /// (a Cartoon render, a render's Gaussian splat layers), and put back after it.
    void setDrawForRender(bool forRender);
    bool drawForRender() const { return m_drawForRender; }

    // --- The LIGHT OBJECTS (scenelight.h): point, spot, area and sun lights the user places ---
    /// The scene's light objects, in the order they were added. The PBR mode shades with the
    /// first kMaxViewportLights enabled ones; a render engine is handed them all.
    const std::vector<SceneLight>& lights() const { return m_lights; }
    /// Replaces the whole list (an edit, an undo, a project opened). The selected light is kept
    /// where it still exists.
    void setLights(std::vector<SceneLight> lights);
    /// Bumped whenever the list changes in any way (the Lights tab and the Rendered viewport
    /// mode re-read on it).
    std::uint64_t lightsRevision() const { return m_lightsRevision; }
    /// The selected light's index, or -1. A light and a model are never selected together:
    /// selecting one clears the other.
    int  selectedLight() const;
    void setSelectedLight(int index);
    /// The light whose marker is under pixel (@p x, @p y) of a @p width × @p height view through
    /// @p camera (window coordinates, as the joint pick's), nearest the camera first; -1 on a miss.
    int pickLight(const Camera& camera, float x, float y, float width, float height,
                  const std::vector<char>* passedOver = nullptr) const;
    /// The world AABB of what a light is aimed AT: the active figure's, else the union of every
    /// model's — each where it IS as posed (Model::posedBounds: a figure moved in her pose takes
    /// her box with her). False with nothing in the scene.
    bool subjectBounds(glm::vec3& outMin, glm::vec3& outMax) const;

    /// THE MODEL A CLICK IS ON (@p ray: the cursor's, world space), -1 for none. What the
    /// cursor is on comes first: the nearest SURFACE along the ray — a figure's or a prop's
    /// triangles (a see-through one included: a click on her hair is a click on her), a
    /// Gaussian splat scene where it covers the pixel by a half or more (Model::pickExact) —
    /// then a splat scene that is fainter there, and only when the cursor is on no surface at
    /// all the nearest model whose BOX the ray enters (a click just off a lone figure still
    /// selects it). Until 2026-11-12 it was the box alone: a figure's box is
    /// her posed joints plus a flesh margin, as wide as her arms, and with a capture close
    /// behind her every click on the capture entered her box first and selected her.
    int pickModel(const Ray& ray) const;
    /// The nearest surface of a model that is NO figure along @p ray that HIDES what is behind
    /// it — a prop's opaque mesh, a splat scene where it covers the pixel (Model::ModelHit::
    /// tSolid) — in @p tOut; false with none. What the joint pick asks before it takes a joint:
    /// a click on a capture or a prop is not a click on the figure behind it, nor on a joint
    /// that merely projects nearby. (A see-through surface does not count: a figure behind a
    /// pane of glass is still posed by clicking her.)
    bool otherSurfaceAt(const Ray& ray, float& tOut) const;

    /// The world AABB to frame for "frame selected": the selected model's, else the union of
    /// every model's (a posed figure's bounds go with her hips and follow her joints — see
    /// Model::posedBounds). Returns false with nothing to frame.
    bool framingBounds(glm::vec3& outMin, glm::vec3& outMax) const;

    /// Removes the model at @p index (no-op if out of range). The caller MUST have ensured the GPU
    /// is idle first (the model's buffers/descriptors may be referenced by in-flight frames) —
    /// VulkanRenderer::deleteModel() does this.
    void removeModel(std::size_t index);

    /// TAKES the models at @p indices — ascending, each once — out of the scene ALIVE and hands
    /// them over in that order: a delete that can be undone parks them (VulkanWindow's
    /// vulkanwindow_models.cpp) and putModels brings them back. A figure is taken WITH every
    /// piece attached to her (the caller lists them): the links between them stay, and her skin
    /// keeps the shade of what she wears. The selection and the active figure follow as for
    /// removeModel. The GPU must be idle (VulkanRenderer::takeModels waits).
    std::vector<std::unique_ptr<Model>> takeModels(const std::vector<int>& indices);
    /// Puts models taken by takeModels back, each at its index of @p indices (ascending: the
    /// places they had; one past the end is the end), and empties @p models. The selection and
    /// the active figure follow the models that moved up.
    void putModels(const std::vector<int>& indices, std::vector<std::unique_ptr<Model>>& models);

    /// The scene indices of the models ATTACHED to the model at @p index (Model::attachments), in
    /// the order they were attached; empty for a model with none, or out of range.
    std::vector<int> attachmentsOf(int index) const;
    /// The scene index of the figure the model at @p index is attached to, -1 for a model that is
    /// attached to none (or out of range).
    int attachedToIndex(int index) const;

    /// Removes EVERY model, resetting the selection and the active figure — File → New and Open
    /// start from this (the renderer's own delete pass runs first, as for removeModel).
    void clearModels();

    /// The number of imported models, in scene order (the Nth import is index N-1).
    std::size_t modelCount() const;
    /// Bumped whenever a model is added or removed: with it, a model's address says which model
    /// it is (the Rendered viewport mode's scene signature).
    std::uint64_t modelsRevision() const { return m_modelsRevision; }

    /// Model @p index in scene order — the .pss document addresses its figures by this position
    /// (out of range: nullptr).
    Model*       modelAt(std::size_t index);
    const Model* modelAt(std::size_t index) const;
    /// Model @p index, or null where the index names none — a negative one included (-1 is "no
    /// model" throughout the Scene's API: selectedModelIndex, activeFigureIndex, a caller's own).
    Model*       modelOrNull(int index);
    const Model* modelOrNull(int index) const;

    /// Records the key light's depth-only shadow pass (its own render pass on the shadow map).
    /// Call BEFORE the main render pass each frame — it is also where this frame's key-light
    /// direction is computed, and it (re)fits the light's ortho frustum around the scene + its
    /// floor projections, which record() then feeds to the shaders via the UBO. Skipped while
    /// shadows are off or the scene has no casters: the map then keeps its previous contents,
    /// harmless because the parked (degenerate) light matrix makes every lookup read lit
    /// without consulting it (see ShadowPass::fit).
    void recordShadowPass(VkCommandBuffer cmd, uint32_t frameIndex);

    /// Records the selection-outline mask pass — the selected model's silhouette, skinned and
    /// camera-projected, into @p mask (its own render pass, begun and ended here). Call before
    /// the main render pass, like recordShadowPass. Returns false, recording nothing, when no
    /// model is selected (the composite then draws no outline). A selected splat scene's mask
    /// is its accumulated opacity (outlinepass.h): @p asyncSort as recordSplats takes it.
    bool recordOutlinePass(VkCommandBuffer cmd, const Camera& camera, uint32_t frameIndex,
                           const OutlineMask& mask, bool asyncSort = false);

    /// Updates this frame's camera UBO, then records in order: the HDRI backdrop (PBR mode),
    /// the surface passes (opaque, then every model's transparent meshes sorted back-to-front
    /// together, or the hidden-line depth fill) and the wireframe overlay. NOT the line overlay:
    /// the renderer calls recordLineOverlay after this. The caller has begun the render pass and
    /// set the dynamic viewport/scissor.
    /// @p underSeeThrough, given, is recorded between the solid surfaces and the see-through ones
    /// in the lit modes — the renderer's FLOOR GRID: a hair card's soft fringe, an eye's shell, a
    /// pane of glass write no depth, and a grid drawn after them was laid over them at its full
    /// strength (until 2026-12-18 its lines ran across a head of hair as if through it). In the
    /// other fills, and with no model, it is recorded last.
    void record(VkCommandBuffer cmd, const Camera& camera, uint32_t frameIndex,
                const std::function<void()>& underSeeThrough = {});
    /// The line overlays alone (skeleton, pin markers, light markers, VR pointers, the
    /// orthographic floor line — even with no models), without touching the camera block: for
    /// the renderer to call AFTER the floor grid, inside the pass record() ran in, so the grid's
    /// lines and its contact shadow never blend over a marker. Nothing is drawn for a clean
    /// frame (a picture: setCleanFrame).
    void recordLineOverlay(VkCommandBuffer cmd, const Camera& camera, uint32_t frameIndex);
    /// THE RENDERED MODE's scene pass: this frame's camera block and the LINE OVERLAYS alone (the
    /// light objects' markers, the pins, the skeleton, the floor line: recordLineOverlay) — the
    /// meshes and the backdrop are in the path-traced picture the renderer has drawn first
    /// (tracedview.h).
    void recordOverlays(VkCommandBuffer cmd, const Camera& camera, uint32_t frameIndex);
    /// The GAUSSIAN SPLAT pass (splatcloud.h): every splat model's cloud, sorted far-first for
    /// this view and alpha-blended, depth-tested against the opaque geometry. Recorded by the
    /// renderer AFTER the grid, so the floor's lines lie under a capture's floor instead of
    /// drawing across its legs (a splat writes no depth). No-op without a splat model.
    /// @p cut is the splat shader's floor cut (SplatPushConstants::cut; zero = every splat).
    void recordSplats(VkCommandBuffer cmd, const Camera& camera, uint32_t frameIndex, bool asyncSort = false,
                      const glm::vec4& cut = glm::vec4(0.0f));
    /// Writes frame slot @p frameIndex's camera block for @p camera — what record() and
    /// recordOverlays() do on their way, for a pass sequence that runs neither (the offscreen
    /// splat layers of a render: VulkanRenderer::renderSplatLayers).
    void writeCameraUbo(const Camera& camera, uint32_t frameIndex);
    /// THE SPLAT LAYER'S OCCLUDERS, depth only, inside the scene pass (the camera block of
    /// @p frameIndex written): with @p opaque the opaque meshes (the hidden-line fill: for a pass
    /// that drew no surface of its own — the Rendered mode's, a render's front layer), and always
    /// the SEE-THROUGH ones where they have enough coverage (depthcutout.frag; @p fine: from a
    /// twelfth, else from a half) — without which a capture behind a head of hair cards was
    /// drawn over the hair.
    void recordSplatOccluders(VkCommandBuffer cmd, uint32_t frameIndex, bool opaque, bool fine);
    /// The occluder pipeline's shaders (the renderer hands them over once the scene exists).
    void buildSplatOccluderPipeline(VkRenderPass renderPass, const std::vector<char>& vertSpirv,
                                    const std::vector<char>& fragSpirv);
    /// The cut-card pipeline of every lit mode (ScenePipelines::cardCutout), likewise.
    void buildCardCutoutPipeline(VkRenderPass renderPass, const std::vector<char>& vertSpirv,
                                 const std::vector<char>& fragSpirv);
    /// The shadow map's card pipeline (ScenePipelines::shadowCutout: hair, lashes and brows
    /// cast the shape they are cut to), against the shadow map's own pass.
    void buildShadowCutoutPipeline(const std::vector<char>& vertSpirv, const std::vector<char>& fragSpirv);
    /// The selection outline's card pipeline (ScenePipelines::outlineCutout: a selected hair's
    /// outline), against the OutlineMask's pass, likewise.
    void buildOutlineCutoutPipeline(VkRenderPass maskPass, const std::vector<char>& vertSpirv,
                                    const std::vector<char>& fragSpirv);
    /// The ORDER buffer's slot of a splat scene for this frame: the desktop frames alternate theirs
    /// with the frame in flight; VR Mode's two eyes (one VR frame in flight, waited for before the
    /// next records, the same far-first order for both) share slot 0, so the order is copied once a
    /// frame. recordSplats and recordOutlinePass must agree on it: one definition.
    static uint32_t splatOrderSlot(uint32_t frameIndex, bool asyncSort) { return asyncSort ? 0u : frameIndex; }
    /// Whether any model is a Gaussian splat cloud (the renderer records the photo pass only then).
    bool hasSplats() const;
    /// Whether the selected model is a Gaussian splat cloud (the composite then reads the outline
    /// mask as accumulated opacity — see outlinepass.h).
    bool selectedIsSplat() const;
    /// Whether any model has meshes — the opaque pass drew something, so the SSS blur and the
    /// specular it adds back have work (a scene of splats alone, or empty, skips them).
    bool hasMeshes() const;

    // The grid's ground shadow samples the scene's shadow map through the scene-wide set 3 (the
    // IBL set — binding 2 is the shadow map). Grid's pipeline is built against this layout and
    // binds this set at record time, with the matching light matrix from lightViewProj().
    VkDescriptorSetLayout iblSetLayout() const;
    VkDescriptorSet       iblSet() const;
    /// The camera block's layout and this frame slot's set (the image backdrop reads the eye ray
    /// and the key light's matrix through it: backdroplayer.h). The block itself is written when
    /// the scene records the frame (record / recordOverlays), before the frame is submitted.
    VkDescriptorSetLayout cameraSetLayout() const;
    VkDescriptorSet       cameraSet(uint32_t frameIndex) const;
    const glm::mat4&      lightViewProj() const;

    // --- Posing UI ---
    /// Whether there is a figure to pose: an ACTIVE figure that is also the selection (or
    /// nothing else is selected) — see figureModel().
    bool hasPosableFigure() const;
    /// The ACTIVE figure — the one every posing call (selection, IK, FK, pins, pose
    /// snapshot, ground) addresses: the figure whose joint was last clicked (selectBoneAt
    /// searches every figure's joints), else the first figure in the scene. -1 without one.
    int  activeFigureIndex() const;
    /// Makes model @p index the active figure (no-op unless it is a figure) — and the SELECTED
    /// model, so the outline follows the posing target. Undo/redo restores the figure a pose
    /// snapshot was taken from through this before applying it.
    void setActiveFigure(int index);
    /// Show/hide the skeleton overlay (drawn over the figure so the joints — always grabbable,
    /// drawn or not — can be seen).
    void setShowSkeleton(bool on);
    bool showSkeleton() const;
    /// The VR controllers' pointer rays, drawn by the line overlay from now on (VR Mode sets
    /// them every frame; empty = none, the state outside VR Mode).
    void setVrPointerLines(std::vector<PointerLine> lines);
    /// The scene cameras' markers, drawn by the line overlay from now on (the window hands them
    /// over whenever the cameras or the view change; empty = none).
    void setCameraMarkers(std::vector<CameraMarker> markers);

    // --- Shading ---
    /// Selects the viewport shade mode: an index into the picker's table (scene/shademode.h),
    /// whose row says which mesh.frag mode shades the surface (written into the per-frame camera
    /// UBO — no pipeline swap for that) and whether record() draws the surface at all, a
    /// hidden-line depth fill, and/or a wireframe overlay. Clamped into the table's range.
    void setShadeMode(int mode) {
        m_shadeMode = mode < 0 ? 0 : (mode >= kShadeModeCount ? kShadeModeCount - 1 : mode);
    }
    int  shadeMode() const { return m_shadeMode; }
    /// The current mode's table row, and whether it is in the PBR family (PBR Shaded and its
    /// specular-only view) — the modes that render linear HDR through the image-based path, so
    /// the HDR post chain (SSS, bloom, ACES) and the HDRI backdrop run only for them.
    const ShadeMode& shadeModeSpec() const { return shadeModeAt(m_shadeMode); }
    bool             isPbr() const { return fragModeIsHdr(shadeModeSpec().fragMode); }
    /// Selects the figure joint a click at pixel (@p px, @p py) of a @p vpW × @p vpH viewport is
    /// ON (pickBoneAt: the joint of the posed skin under the cursor; for a click just off the
    /// silhouette, the 2D joint pick of bonepicker.h), makes its figure the active one and sets
    /// the IK grab point. Returns the selected bone index, or -1 on a miss — the selection is
    /// then left as it was.
    int selectBoneAt(float px, float py, float vpW, float vpH, const Camera& camera);
    /// Selects the figure joint nearest the world point @p point within @p radius (metres) — a VR
    /// controller's HAND GRAB: the joint is taken where the hand is, its grab point the joint
    /// itself. Every figure's joints compete, the nearest of any figure wins and its figure
    /// becomes the active one. Returns the selected bone, or -1 with none within reach.
    int selectNearestBone(const glm::vec3& point, float radius);
    /// THE HOVER HIGHLIGHT (2026-12-31; selectionstyle.h): lights, faintly, the part whose joint a
    /// click at the pixel would select — the click's own pick (pickBoneAt) with nothing selected —
    /// and unlights every other figure's. True when what is lit changed (a frame is then wanted).
    bool hoverJointAt(float px, float py, float vpW, float vpH, const Camera& camera);
    /// Sets the hovered joint directly (@p model -1 or @p bone -1: none anywhere). True when it changed.
    bool setHoverJoint(int model, int bone);
    /// The hovered joint: its figure and bone. False (and -1, -1) with none.
    bool hoverJoint(int& model, int& bone) const;
    /// The pick selectBoneAt and shiftPressBoneAt share: the figure, the bone and the grab point
    /// under the pixel, with no selection made. False on a miss.
    bool pickBoneAt(float px, float py, float vpW, float vpH, const Camera& camera, int& outModel, int& outBone,
                    glm::vec3& outGrab);
    /// A SHIFT press at the pixel (THE GROUP, 2026-10-27): the same pick, but the selection is
    /// EXTENDED rather than replaced — the picked joint becomes the PRIMARY (Armature::makeGroupPrimary),
    /// the previous selection joining the group, and its grab point is set; @p wasMember says whether
    /// it was a member already (a CLICK then removes it: removeGroupBone). A pick on another figure
    /// than the active one, or of a finger or a toe, or with nothing selected, is a plain selection.
    /// Returns the primary, or -1 on a miss.
    int shiftPressBoneAt(float px, float py, float vpW, float vpH, const Camera& camera, bool& wasMember);
    /// Removes @p bone from the active figure's group (Armature::removeFromGroup).
    bool removeGroupBone(int bone);
    /// The active figure's group secondaries (empty without a figure).
    std::vector<int> groupBones() const;
    /// Diagnostics (the scripted test): puts the active figure's selection and group back
    /// (Armature::restoreSelection) after a by-name lookup replaced them.
    void restoreSelection(int primary, const std::vector<int>& secondaries);
    /// A/B probe (the scripts' `pick2d on|off`): the 2D projection pick alone, as before the
    /// skin cast of 2026-09-26 — which parts a click may reach through others.
    void setPick2D(bool on) { m_pick2D = on; }
    /// True if a joint is currently selected on the figure.
    bool hasSelectedBone() const;
    /// Selects the posable figure's bone named @p name (diagnostics / the IK benchmark).
    int selectBoneByName(const std::string& name);
    /// Rotates the selected joint by @p deltaEulerDegrees (accumulated), re-posing the figure.
    void nudgeSelectedBone(const glm::vec3& deltaEulerDegrees);
    /// The selected joint's TRANSFORM DIALS (the Properties tab's joint page; Armature::jointDial): its name and
    /// the three dials' values and ranges as the pose stands — invalid without a posable figure or
    /// a selected joint. The joint is the one the selection HIGHLIGHTS (the user's, through a
    /// landing bounce).
    JointTransform selectedJointTransform() const;
    /// Turns dial @p dial (a JointDialKind) of the selected joint to @p value. True if the pose
    /// changed — the pose may rest short of the value (the limits, the FK collision stop). The
    /// other joints of a Shift+click selection turn with it: by the same CHANGE on their own
    /// 0-100 scales — the change in what is ASKED, from @p previousAsk (the value last asked of
    /// this dial in the open edit) when given, else from the primary's value as it stands — or,
    /// @p absolute (the restore buttons), to @p value themselves.
    bool setSelectedJointDial(int dial, float value, bool absolute = false, const float* previousAsk = nullptr);
    /// How turning dial @p dial of the selected joint moves its limb, as the pose stands
    /// (Armature::jointDialSweep) — what the viewport's mouse mode follows. False without a
    /// selected joint or for a motion the joint does not have.
    bool selectedJointDialSweep(int dial, JointDialSweep& sweep) const;
    /// The "pose settled" hook after an interactive pose edit: re-evaluates the figure's pose
    /// corrective weights now (they blend live on the GPU during a drag anyway) and prints the
    /// active ones under POSESTUDIO_DUMP_CORRECTIVES — see Model::refreshCorrectives.
    void finalizePose();

    // --- Full-body IK (a plain drag on a joint; Ctrl+drag is a scoped drag — the grabbed chain
    // alone — or, on the hips, the figure move: IkScope) ---
    /// Begins an FBIK drag of the figure's selected joint: ground contacts are detected and become
    /// the anchor/pins, and the balance support polygon is captured. Returns false without a
    /// figure or selection.
    bool beginBoneIkDrag(IkScope scope = IkScope::Body);
    /// One FBIK drag update: solves the whole body so the selected joint reaches toward
    /// @p targetWorld (feet stay planted, CoM auto-balanced), then re-poses the figure. Returns
    /// true if the pose actually changed (false: the solve left the pose where it was — no redraw needed).
    bool dragBoneIkTo(const glm::vec3& targetWorld);
    /// One animated release-settle step (see Armature::settleIkTick): call at the drag tick rate
    /// after release until it returns false, then endBoneIkDrag().
    bool settleBoneIkTick();
    /// Ends the FBIK drag (the pose stays; call finalizePose() to settle correctives, as with any
    /// pose drag).
    void endBoneIkDrag();
    /// The point of the selected bone the user took hold of (Armature::ikGrabPointWorld): the
    /// IK drag's plane passes through it and its targets are where IT should go.
    bool ikGrabPointWorld(glm::vec3& out) const;
    /// The posable figure's runtime skeleton, read-only, or null (diagnostics — see Model::armature).
    const Armature* figureArmature() const;
    /// Diagnostics (the IK benchmark): puts the grab point @p share of the way along the rigid
    /// limb segment the selected bone belongs to (Armature::setIkGrabOnSegment).
    void setIkGrabOnSegment(float share);
    // --- User joint pins (forwarded to the figure; see Armature::togglePinSelectedBone) ---
    bool togglePinSelectedBone();
    bool selectedBonePinned() const;
    bool hasPinnedBones() const;
    void unpinAllBones();
    // --- JOINED PINS: joints pinned to each other (Armature::pinBonesTogether) ---
    /// What "Pin Together" would do to the active figure's selection: +1 pin, -1 release, 0 nothing.
    int selectionJoinState() const;
    /// Does it; the number of pairs made (> 0) or released (< 0).
    int togglePinSelectionTogether();
    // --- THE PIN POINTS of the joined pins: where on the body each end is attached, on ANY
    // figure of the scene (the markers are drawn on every one). A point is moved by dragging its
    // marker over the figure (the window's gesture: vulkanwindow_pose.cpp).
    /// The pin point whose marker is under pixel (@p x, @p y) of a @p width x @p height view
    /// through @p camera — the nearest on screen within a marker's width, the nearer to the eye
    /// of two that coincide — or an invalid ref.
    PinPointRef pickPinPoint(const Camera& camera, float x, float y, float width, float height) const;
    /// Where it is now (world space); false for a ref that names none.
    bool pinPointWorld(const PinPointRef& ref, glm::vec3& out) const;
    /// True while it is still at the joint its pin was made on.
    bool pinPointAtJoint(const PinPointRef& ref) const;
    /// MOVES it to what @p ray (the cursor's, world space) is on, on the pin's own figure: the
    /// point @p depth of the way THROUGH the body part there — 0 the skin under the cursor, 0.5
    /// its middle (in a wrist, not on it), 1 the skin on the far side — rigid with the bone that
    /// carries that flesh. The part's depth counts up to kPinPointMostDepth of it (a ray that
    /// runs the length of a torso does not put the point half a metre in). False when the ray
    /// misses the figure — the point stays where it is — or nothing changed.
    bool movePinPointTo(const PinPointRef& ref, const Ray& ray, float depth);
    /// Moves it onto @p bone's rigid limb segment, @p share of the way along (the scripts' way).
    bool movePinPointOnSegment(const PinPointRef& ref, int bone, float share);
    /// Puts it back at its joint / releases its pin altogether. False when nothing changed.
    bool resetPinPoint(const PinPointRef& ref);
    bool removeJoinedPin(const PinPointRef& ref);
    /// The pin point the overlay draws LIT (under the cursor, or being dragged); invalid = none.
    void               setPinPointMark(const PinPointRef& ref) { m_pinPointMark = ref; }
    const PinPointRef& pinPointMark() const { return m_pinPointMark; }
    /// The most of a body part's depth a dragged pin point's @p depth share is taken of (metres).
    static constexpr float kPinPointMostDepth = 0.30f;
    // --- Pose utilities on the ACTIVE figure (see Armature::resetBone / mirrorPose) ---
    bool resetSelectedJoint(bool subtree);
    void resetPose();
    void mirrorPose();
    bool mirrorSelectedLimb();
    /// The posable figure's current lowest world height (see Model::groundGap); false without one.
    /// The viewport's ground button animates the drop from this through translateModelY.
    bool figureGroundGap(float& lowestY) const;
    /// The active figure's HAIR's lowest drawn point (Model::hairLowestY). False with no hair.
    bool figureHairLowest(float& lowestY) const;
    /// Translates model @p index along world Y — the animated ground drop addresses the model it
    /// STARTED on by index, since undo can switch the active figure mid-fall. No-op for a bad index.
    void translateModelY(int index, float dy);
    /// THE LANDING BOUNCE of model @p index (Armature::beginLandingBounce: a figure dropped onto
    /// her feet absorbs the landing, deeper the faster she came down) — addressed by index like
    /// the drop it follows. begin: true when a bounce began (false: she did not land on her feet,
    /// or the model is no figure); tick: false once it is over; end: the pose she landed in.
    bool beginLandingBounce(int index, float impactSpeed);
    bool landingBounceTick(int index, float seconds);
    void endLandingBounce(int index);
    /// THE HANGING FEET COME DOWN FLAT (Armature::beginHangFeetLanding) on model @p index: feet a
    /// lift left hanging — the lift-off's tiptoe, the dangle's point — go flat again under the
    /// Ground button's fall. begin: true when she has such feet (the pose is not changed); pose:
    /// @p hang of the way from flat (0) to as found (1); poseForFall: by what is left of the drop;
    /// end: the landing is over, the feet stay as posed.
    bool beginHangFeetLanding(int index);
    void poseHangFeet(int index, float hang);
    void poseHangFeetForFall(int index, float remaining, float total);
    void endHangFeetLanding(int index);
    /// THE SOFT BREASTS (Armature::tickSoftBody) on model @p index: the fall's tick, its tail's
    /// test and rest; the settings applied to every figure; the active figure's swing (scripts).
    bool  tickSoftBody(int index, float dt);
    bool  softBodyMoving(int index) const;
    void  settleSoftBody(int index);
    /// A change that is no drag is about to move model @p index (Armature::primeSoftBody).
    void  primeSoftBody(int index);
    /// Returns the models whose hair a dial has woken, for the caller's soft tail to tick.
    std::vector<int> applySoftBodySettings();
    float breastSwingDeg(int side) const;
    float breastHangMm(int side) const;
    float breastSideMm(int side) const;
    float breastUpMm(int side) const;
    /// THE DENT (breastdent.h): the active figure's breasts' drawn skin read against the limbs'
    /// for the pose as it stands (each recorded frame does it; a script's metric may come first).
    void  refreshBreastDent();
    float buttockMoveMm(int side) const; ///< THE SOFT BUTTOCKS: how far the left (0) / right (1) cheek has moved (mm).
    float thighMoveMm(int side) const;   ///< THE SOFT THIGHS: how far the left (0) / right (1) thigh's flesh has moved (mm).
    /// FOLD CONTACT: how far the two segments of the active figure's fold @p fold (a knee, an elbow:
    /// Armature::fold) stand inside each other in the pose as it is drawn (Model::foldOverlap).
    foldcontact::Report foldOverlap(int fold, bool bare = false);
    /// THE FIGURE'S PLACE AND HEADING on the active figure (the Properties tab's Transform group):
    /// position in world centimetres; the rotation as turn / tip / tilt (`axis` 0/1/2) in degrees.
    /// True when something moved.
    bool  setFigurePosition(int axis, float cm);
    bool  setFigureRotationDeg(int axis, float degrees);
    /// A STATIC model's scale in percent of its imported size along its own @p axis (0 X, 1 Y,
    /// 2 Z; -1 all three — the Properties tab's Scale rows, the scripts' `scale`); for the FIGURE
    /// being posed her Scale, one value for all three axes whatever @p axis says
    /// (Model::setFigureScale). False with nothing to scale or nothing changed.
    bool setFigureScalePct(int axis, float pct);
    /// A selected STATIC model's size along its own @p axis (0 X, 1 Y, 2 Z) set to @p metres —
    /// its scale on that axis, its imported box's extent being the 100 % (the Dimensions group).
    /// False for a figure, a null, a flat side or nothing selected.
    bool setStaticSize(int axis, float metres);
    /// The Properties tab's Dimensions for the selection (ObjectDimensions): a static model's box
    /// times its scale, or a SELECTED figure's posed body along her axes and her standing height.
    /// A figure's costs a skin pass when her pose has moved (GroundSampler::posedExtents).
    ObjectDimensions selectedDimensions() const;

    // --- THE MATERIALS TAB (materialparams.h; scenematerials.cpp): the selected object's materials.
    // (A "zone" in code is one Mesh: one material of its object. The user reads "material".)
    /// What the tab shows: the selected model's materials, which are selected, and the active
    /// one's values as they stand and as imported. Invalid without a selected model with meshes.
    MaterialView materialView() const;
    /// Whether materialView() would differ from an earlier one, as a key to compare — the frame
    /// notify's test, made every rendered frame without building the view (MaterialViewKey).
    MaterialViewKey materialViewKey() const;
    /// Selects material @p index of the selected model, and it alone (a plain click in the tab's
    /// list). A click on a model's surface selects the material it lands on (selectZoneAt, and the
    /// joint pick). Out of range or -1 = the first.
    void setSelectedZone(int index);
    /// Selects materials @p zones of the selected model with @p active the one the tab shows (the
    /// list's Shift / Ctrl click): out-of-range indices are left out, @p active is added if it is
    /// not among them, and an empty list selects @p active alone (the first, out of range).
    void setSelectedZones(const std::vector<int>& zones, int active);
    /// The selected materials of the selected model, ascending, the active one (selectedZoneIndex)
    /// always among them; empty with no model selected.
    std::vector<int> selectedZones() const;
    /// Casts @p ray against the SELECTED model's surface and selects the material it hits, it
    /// alone (a plain click on a model: the joint pick does the same for a figure's skin). False
    /// on a miss.
    bool selectZoneAt(const Ray& ray);
    /// Sets the materials @p zones of the selected model to @p params, each its own (the tab's
    /// edit, made by the window on every selected material). Out-of-range indices are skipped;
    /// the smoothing is brought in line once at the end. True if anything changed.
    bool setZoneMaterials(const std::vector<int>& zones, const std::vector<MaterialParams>& params);
    /// THE SMOOTHING: brings model @p model's geometry in line with what its zones' materials
    /// ask (Model::applySmoothing, after the device has gone idle). Every call here that sets
    /// material values ends with it; a caller that sets them on the Model itself — a project's
    /// load — calls it afterwards. True if any geometry changed.
    bool syncSmoothing(int model);
    /// AN ATTACHED MODEL'S OCCLUSION FOLLOWS ITS CUT-OUTS (Model::occlusionStale): the first
    /// attached model whose baked occlusion is no longer the one its masks ask for — or that has
    /// none yet — (null: none); the model of that serial while it is still in the scene (a bake
    /// names its model so: Model::serial); a finished bake taken in (after a device wait: new
    /// vertex buffers, hers too — false where the model has gone or changed since); and
    /// syncAttachedOcclusion(), every such model's bake made here and now, on the calling thread
    /// (seconds to most of a minute on a dense hairstyle: a scripted run's, before a shot — the
    /// window bakes in the background, VulkanWindow::syncHairShade).
    Model* staleAttachedModel() const;
    Model* modelOfSerial(std::uint64_t serial) const;
    bool   applyOcclusionBake(std::uint64_t serial, const ModelOcclusionBake& bake);
    bool   attachedOcclusionStale() const { return staleAttachedModel() != nullptr; }
    bool   syncAttachedOcclusion();
    /// Every zone material of model @p model in mesh order (an undo snapshot), and its
    /// re-application. Empty / no-op for a bad index.
    std::vector<MaterialParams> captureMaterials(int model) const;
    void applyMaterials(int model, const std::vector<MaterialParams>& materials);
    /// The materials @p zones of the selected model back to their imported values, each its own —
    /// keeping whether each is shown (the eye is no value a reset puts back). True if anything
    /// changed.
    bool resetZoneMaterials(const std::vector<int>& zones);
    /// THE TEXTURE SLOTS (the tab's Textures group; the Qt layer decodes and derives, this applies):
    /// the plain image mesh @p mesh of model @p model carries in slot @p map now or as @p imported
    /// (null = none; @p channel its packed channel), and the replacement — @p plain + @p channel +
    /// @p gpuImage (the derived upload, see Mesh::setSlotImage) with @p source recorded — after a
    /// device wait (the mesh's descriptor set is rewritten). A slot is the zone's own: never
    /// linked across zones. The selected zone's index is selectedZoneIndex() (-1 without one).
    std::shared_ptr<const DecodedImage> meshSlotImage(int model, int mesh, MaterialMap map, bool imported, int* channel = nullptr) const;
    bool setMeshTexture(int model, int mesh, MaterialMap map, const std::shared_ptr<const DecodedImage>& plain, int channel,
                        const std::shared_ptr<const DecodedImage>& gpuImage, const std::string& source);
    int  selectedZoneIndex() const;
    /// THE CARTOON MAPS (scene/toonmap.h; the Qt layer makes them off the GUI thread, this says
    /// which are wanted and binds what comes back). toonMapSources: every image some mesh's base
    /// color binding shows whose cartoon map is not the one made with @p options — each once per
    /// KIND of surface showing it (an eyeball's surfaces have a map of their own: ToonMapOf::eye;
    /// @p options' own eye flag is not read). setToonMaps: binds each made map to every mesh of
    /// its kind showing its source, after ONE device wait; a null map records that none could be
    /// made. Returns how many meshes took one. eyeSurfaceCount: the scene's eyeball surfaces.
    std::vector<ToonMapOf> toonMapSources(const ToonMapOptions& options) const;
    int setToonMaps(const std::vector<ToonMapOf>& maps, const ToonMapOptions& options);
    int eyeSurfaceCount() const;
    /// THE OVERLAYS (materialoverlay.h; the Qt layer decodes and composites, this stores): mesh
    /// @p mesh's stack as it stands, its replacement (the values — the slots the stack is painted
    /// into are then rebound through setMeshTexture), the zone's material source for slot
    /// @p map as recorded ("" / kImportedTexture / a path), and the zones an overlay on the mesh
    /// is painted on (Model::overlayZones; empty for a bad index).
    std::vector<MaterialOverlay> meshOverlays(int model, int mesh) const;
    bool                         setMeshOverlays(int model, int mesh, const std::vector<MaterialOverlay>& overlays);
    /// The overlays' METAL (Mesh::setMetalBaked): mesh @p mesh's Metallic value as it stands, the
    /// value its bound parameter map was baked for (negative: not baked), and that record's setter.
    float                        meshMetalness(int model, int mesh) const;
    float                        meshMetalBaked(int model, int mesh) const;
    void                         setMeshMetalBaked(int model, int mesh, float scalar);
    std::string                  meshSlotSource(int model, int mesh, MaterialMap map) const;
    std::vector<int>             overlayZones(int model, int mesh) const;

    // --- Pose snapshot (for undo/redo) ---
    std::vector<std::pair<std::string, glm::vec3>> capturePose() const;
    void applyPose(const std::vector<std::pair<std::string, glm::vec3>>& pose);

    /// Saves / loads the figure's pose snapshot (rotations + the @trans:/@pin: rows) to/from a
    /// plain-text file (posefile.h). Returns false if there's no figure, the file can't be
    /// opened, or (load) the file is malformed — in which case the pose is left untouched.
    bool savePose(const std::string& path) const;
    bool loadPose(const std::string& path);

private:
    /// The figure the posing API addresses: the ACTIVE figure (activeFigureIndex — the last
    /// clicked, else the first), but ONLY while it is the selection or nothing is selected.
    /// With a different model selected (an OBJ next to a figure) it is null, so every pose
    /// utility no-ops and hasPosableFigure() greys the actions — they must never edit a figure
    /// that isn't the outlined selection.
    Model*       figureModel();
    const Model* figureModel() const;
    /// The selected model when it is STATIC (no skeleton: an OBJ, a splat scene) and no figure is
    /// active — what the Properties tab's Transform group places then; else null.
    Model*       selectedStaticModel();
    const Model* selectedStaticModel() const;
    /// The union of every model's bounds as posed (Model::posedBounds — what subjectBounds and
    /// framingBounds fall back to); false with nothing that has bounds.
    bool unionBounds(glm::vec3& outMin, glm::vec3& outMax) const;
    /// record()'s transparent pass: every model's see-through meshes, sorted back-to-front
    /// together and drawn after the opaque pass (the caller has bound the camera and IBL sets).
    /// @p cutCards leaves out the masked cards cut under that rule (they have been drawn as cut
    /// surfaces with the opaque meshes: Model::recordCutoutCards) — or, under the photoreal
    /// rule, draws their FRINGE in their place (ScenePipelines::cardFringe: what the cut left of
    /// each pixel's coverage, blended; POSESTUDIO_CARDS_NO_FRINGE=1 leaves it out).
    void recordTransparent(VkCommandBuffer cmd, const Camera& camera, uint32_t frameIndex,
                           std::optional<CardCut> cutCards = std::nullopt, bool skipEyeDressing = false);
    /// writeCameraUbo for the shade-mode row @p spec — record() passes the row it draws with,
    /// which is not always the picker's (a wire mode on a device without wire pipelines).
    void writeCameraUbo(const Camera& camera, uint32_t frameIndex, const ShadeMode& spec);
    /// The tail the joint selections share (selectBoneAt, selectNearestBone, a Shift press that
    /// falls back to a plain selection): model @p model becomes the active figure — the previous
    /// figure's joint selection cleared —, its bone @p bone the selection, @p grab (world) the
    /// IK grab point, and, given one, @p zone the Materials tab's zone. Returns the bone
    /// selected (a face-rig bone selects the head: Armature::posingBone).
    int selectPickedBone(int model, int bone, const glm::vec3& grab, int zone = -1);

    VulkanContext& m_context;

    // Member order = reverse destruction order (after ~Scene's explicit model teardown): the
    // shared layouts/pipelines outlive the passes built against them, which outlive the maps
    // and models that bind through them.
    // The layouts, camera sets, IBL/shadow set, fallbacks, and mesh pipelines (scenepipelines.h).
    std::unique_ptr<ScenePipelines> m_pipelines;
    // The scene's other passes/overlays (each owns its pipeline + targets/buffers): the key-light
    // shadow pass (also the fitted light matrix + the shadow map bound as set 3 bindings 2/3),
    // the selection-outline mask pass, and the line overlay (skeleton, pins, floor line).
    std::unique_ptr<ShadowPass>     m_shadowPass;
    std::unique_ptr<OutlinePass>    m_outlinePass;
    std::unique_ptr<LineOverlay>    m_lineOverlay;
    // Image-based lighting: the prefiltered specular cubemap + BRDF LUT the scene-wide set 3
    // samples, (re)uploaded by applyBakedEnvironment() when the environment changes.
    std::unique_ptr<IblMaps>        m_iblMaps;

    std::vector<std::unique_ptr<Model>> m_models;
    std::uint64_t m_modelsRevision = 0; ///< See modelsRevision().
    int m_activeFigure = -1;  ///< See activeFigureIndex(): the posing target among the figures.
    bool m_pick2D = false;    ///< See setPick2D().
    int m_selectedModel = -1; ///< See selectedModelIndex(): the outlined model (-1 = none).
    int m_selectedZone = -1;  ///< See selectedZoneIndex(): the selected model's ACTIVE material, the one the Materials tab shows (-1 = the first).
    std::vector<int> m_selectedZones; ///< See selectedZones(): the others selected with it (empty = the active one alone).
    int m_pickedZone = -1;    ///< The zone the last skin cast of pickBoneAt landed on (selectBoneAt reads it).

    int m_shadeMode = kDefaultShadeMode; // picker-table index (shademode.h)
    // The key light's world direction this frame (keyLightDirection), computed once by
    // recordShadowPass — which always precedes record() in a frame — and reused by the UBO fill.
    glm::vec3 m_keyLightDir{0.0f, 1.0f, 0.0f};

    // Lighting environment: the baked diffuse-irradiance SH (feeds the per-frame camera UBO so the PBR
    // mode is image-based-lit) and the environment-independent split-sum BRDF LUT (integrated once,
    // reused on every re-bake). The prefiltered specular cubemap lives in m_iblMaps. A CPU-baked
    // BakedEnvironment (SH + specular) is applied via applyBakedEnvironment(); no source image is kept.
    EnvironmentSH    m_environmentSH;
    BrdfLut          m_brdfLut;
    LightingSettings m_lighting; // live exposure/diffuse/specular/fill/key/rotation/tonemap dials (Environment panel)
    ToonSettings     m_toon;     // the cartoon renderer's settings (Cartoon tab)
    bool             m_cleanFrame = false; // see setCleanFrame
    bool             m_environmentBackdropHeld = false; // see setEnvironmentBackdropHeld
    std::vector<SceneLight> m_lights;          // the light objects (see lights())
    Headlamp                m_headlamp;        // the camera's own light (see setHeadlamp)
    bool                    m_headlampHeld = false; // see setHeadlampHeld
    bool                    m_drawForRender = false; // see setDrawForRender
    std::uint64_t           m_lightsRevision = 1;
    int                     m_selectedLight = -1;
    PinPointRef             m_pinPointMark; // the joined pin's marker drawn lit (setPinPointMark)
    SelectionStyle   m_selectionStyle; // the selected-joint highlight's color + opacity (Preferences -> Selection)

    // The transparent pass's per-frame sort list (every model's transparent meshes together,
    // farthest first), kept as a member so the per-frame sort allocates nothing.
    struct TransparentDraw {
        float       distSq;
        Model*      model;
        const Mesh* mesh;
        bool        fringe; ///< a cut card's FRINGE (ScenePipelines::cardFringe), not a blended mesh
    };
    std::vector<TransparentDraw> m_transparentScratch;
};

/// For the length of a scope, the Scene's passes read each object's RENDER visibility switch
/// (Scene::setDrawForRender): a Cartoon render, a render's Gaussian splat layers.
struct SceneRenderDraw {
    explicit SceneRenderDraw(Scene& scene) : m_scene(scene) { m_scene.setDrawForRender(true); }
    ~SceneRenderDraw() { m_scene.setDrawForRender(false); }
    SceneRenderDraw(const SceneRenderDraw&) = delete;
    SceneRenderDraw& operator=(const SceneRenderDraw&) = delete;

private:
    Scene& m_scene;
};

} // namespace pose

#endif // SCENE_H
