// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file model.h
 * @brief One imported model (a static mesh, a rigged figure, or a Gaussian splat scene): its
 *        meshes under a shared transform, the armature that poses it, and the per-frame GPU
 *        pose data the shaders skin with.
 *
 * A Model groups the meshes of one imported file (one Mesh per material group — mesh.h), owns
 * the descriptor pool their set-1 descriptors and its own per-frame set-2 (pose + material)
 * descriptors come from, and carries an Armature (armature.h) — the runtime skeleton, pose,
 * pins, and full-body IK of a skinned figure — whose skinning dual quaternions it uploads per
 * frame in flight, next to the pose correctives' weights (CorrectiveSet), the zones' packed
 * materials, and the CPU copy of its surface that grounding and picking read (GroundSampler).
 * A splat scene has a SplatCloud (splatcloud.h) in place of meshes.
 *
 * THE CLASS IS FOUR TRANSLATION UNITS:
 *   - model.cpp           construction, the per-frame pose and material uploads, the record
 *                         paths, bounds and picking;
 *   - modelmaterials.cpp  the Materials tab's side: the zones' materials, texture slots, overlays
 *                         and smoothing, the opaque / see-through partition, the project's
 *                         overrides, and the cartoon maps' binding;
 *   - modelbake.cpp       bakePosedMesh: the vertex stage on the CPU, for a render engine;
 *   - foldcontactfields.cpp  foldOverlap (beside the fold contacts' bake, whose regions it reads).
 * and the constructor's helpers are free functions beside it: zoneclass.h (what each zone is to
 * the cartoon renderer), softbodyfields.h (the body mesh sample, the soft-body delta fields),
 * foldcontactfields.h (the fold contacts' bake).
 *
 * Every posing call here is a thin forwarder into the armature (the ones that change the pose
 * also refresh this model's correctives, which the armature can't know about); new posing
 * behaviour belongs in the armature, never here — the split is what lets the IK harness drive
 * the real drag loop without Vulkan. Qt-free.
 *
 * AN ATTACHED MODEL (2026-12-18): a hair fitted onto a figure is a model of its own — selected,
 * picked, edited on the Materials tab and deleted as one — ATTACHED to her (attachedTo): its
 * armature FOLLOWS hers (Armature::follow), so it takes her pose at every change of it and its hair
 * moves with her soft body; it builds no rig, soft body, fold contacts or dent of its own, and is
 * never posed by itself. Fitting one onto her, or taking it off, changes nothing of her.
 */

#ifndef MODEL_H
#define MODEL_H

#include "armature.h"      // the skeleton + pose + IK a Model poses through
#include "breastdent.h"    // THE DENT: a limb's impression in a breast's drawn skin
#include "correctiveset.h" // the GPU-blended pose correctives
#include "foldcontact.h"   // foldcontact::Report: how far a fold's two segments stand inside each other
#include "foldcontactfields.h" // FoldRegion: a fold's skin, kept from the bake for that measure
#include "groundsampler.h" // the surface on the CPU: the ground scan and the picks' casts
#include "sceneoutline.h"
#include "mesh.h"
#include "posedmesh.h"     // PosedMesh: a mesh as posed, for a render engine
#include "toonmap.h"       // ToonEyeParts: what an eye's map holds where (the cartoon renderer)
#include "vulkanbuffer.h"
#include "vulkancommon.h"  // kMaxFramesInFlight (per-frame pose buffers)
#include "vulkanhandles.h" // UniqueDescriptorPool

#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

#include <array>
#include <atomic>
#include <limits>
#include <memory>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace pose {

class VulkanContext;
class VulkanTexture;
struct DecodedImage;
struct FigureFitBasis;
struct ModelData;
struct ModelOcclusionBake; // one occlusion bake of an attached model, snapshot to result (Model::beginOcclusionBake; model.cpp)
struct Ray;
class SplatCloud;
struct SplatData;

class Model {
public:
    /// Uploads @p data's meshes (one ImmediateBatch for the whole model — one GPU round-trip),
    /// resolves its pose correctives, builds its armature, and allocates its descriptors:
    /// set 1 per mesh from @p materialSetLayout, and one set 2 per frame in flight from
    /// @p poseSetLayout. Meshes without a given map bind the shared 1x1 fallbacks.
    /// @p attachTo, a FIGURE (isFigure) and @p data skinned, makes the model ATTACHED to her (see
    /// the file comment): its first bones — those whose names are hers, in her order — follow hers.
    Model(VulkanContext& context, const ModelData& data, VkDescriptorSetLayout materialSetLayout,
          VkDescriptorSetLayout poseSetLayout, const VulkanTexture& fallbackDiffuse,
          const VulkanTexture& fallbackNormal, Model* attachTo = nullptr);
    /// A GAUSSIAN SPLAT scene (splatcloud.h): a static model with no meshes and no skeleton,
    /// drawn by the Scene's splat pass; its bounds are the splats' centres'.
    Model(VulkanContext& context, const SplatData& data, VkDescriptorSetLayout splatSetLayout);
    /// A NULL (Create -> Null): a place in the scene with nothing to draw — no meshes, no cloud, no
    /// skeleton, only a transform — shown in the viewport by its marker (lineoverlay.h), clicked
    /// by the small box about its origin (kNullHalfSize), never part of a render.
    struct NullObject {};
    explicit Model(NullObject);
    ~Model();

    /// Whether the model is a null (above).
    bool isNull() const { return m_null; }
    /// Half the side of the box a null is clicked and framed by, and of its marker's axes, in
    /// its own units (metres at a scale of 100 %).
    static constexpr float kNullHalfSize = 0.1f;
    /// Whether the model is a BACKDROP (ModelData::backdrop: a cyclorama) — scenery the scene
    /// stands in. It is drawn, lit and shaded like any model and receives the key light's
    /// shadow, but the shadow map is not FITTED round it (shadowpass.cpp), and the scene's
    /// subject is never it while there is anything else (Scene::subjectBounds).
    bool isBackdrop() const { return m_backdrop; }

    /// The splat cloud of a splat-scene model, else null.
    SplatCloud*       splats() { return m_splats.get(); }
    const SplatCloud* splats() const { return m_splats.get(); }
    /// Whether the model has any mesh to draw (a splat model has none).
    bool hasMeshes() const { return !m_meshes.empty(); }

    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;

    // --- Drawing. Every path first uploads this frame slot's pose data if stale and binds the
    // pose set (bindPose); whichever runs first in a frame does the copies, the rest no-op. ---

    /// Uploads frame slot @p frameIndex's pose data (skin dual quaternions + corrective weights)
    /// if that slot hasn't seen the current pose, and binds the slot's set-2 descriptor at
    /// @p setIndex (2 in the mesh passes, 0 in the position-only shadow/outline passes — set
    /// compatibility is by layout, not index). The Scene's cross-model transparent pass calls
    /// this whenever the model it is drawing changes. No-op for a model with no meshes (which
    /// never created its descriptors).
    void bindPose(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t setIndex,
                  uint32_t frameIndex);

    /// Records the OPAQUE meshes at the current transform (the caller has bound the opaque
    /// pipeline). The transparent meshes are drawn by the Scene, sorted back-to-front across
    /// every model (see transparentMeshes / posedCentroid).
    /// @p highlight false leaves the selected joint's tint out (a picture, not the viewport).
    void recordOpaque(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex, bool highlight = true);
    /// The masked cards CUT under @p rule (Mesh::isCutCard: hair, its scalp cap, lashes, brows),
    /// drawn as solid surfaces cut along their masks, with depth — the caller has bound
    /// ScenePipelines::cardCutout.
    void recordCutoutCards(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex, CardCut rule,
                           bool highlight = true, bool skipEyeDressing = false);

    /// Records EVERY mesh as wireframe edges (the caller has bound the wire pipeline): the
    /// wireframe shade modes' edge overlay, or their whole drawing when there is no surface.
    void recordWire(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex);

    /// Records the OPAQUE meshes as a depth-only surface fill (the caller has bound the
    /// hidden-line pipeline, whose color writes are masked): the surface occludes what lies
    /// behind it — the grid, the far side's wires — while showing the viewport's clear color.
    /// Transparent meshes are left out so an eye's iris wires stay visible through its shells.
    void recordDepthFill(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex);
    /// Records the SEE-THROUGH meshes — cards, shells, panes — as occluders of the Gaussian
    /// splat layer (the caller has bound ScenePipelines::depthCutout): depth where each has
    /// enough coverage, from a half or, @p fine, from a twelfth (depthcutout.frag says why).
    void recordDepthCutout(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex, bool fine);

    /// Records the model's opaque meshes into the depth-only shadow pass (the caller has bound the
    /// shadow pipeline and begun its render pass). Transparent meshes (clear eye shells, cutout
    /// lash/brow cards) are skipped — the pass has no alpha, so they'd cast solid-card shadows.
    void recordShadow(VkCommandBuffer cmd, VkPipelineLayout layout,
                      const glm::mat4& lightViewProj, uint32_t frameIndex);
    /// ... and the MASKED CARDS the photoreal modes cut (Mesh::isCutCard: hair, its scalp cap,
    /// lashes, brows) into the same pass, by their own shape (the caller has bound
    /// ScenePipelines::shadowCutout, whose layout is the mesh pipelines'): each card through
    /// Mesh::record, the light's view-projection carried in the push block's model matrix.
    /// Binds the pose set; nothing for a model with no such card.
    void recordShadowCards(VkCommandBuffer cmd, VkPipelineLayout layout,
                           const glm::mat4& lightViewProj, uint32_t frameIndex);

    /// Records the model's silhouette into the selection-outline mask pass (the caller has
    /// bound the mask pipeline and begun its render pass): every mesh, skinned and projected by
    /// the camera's @p viewProj, except opacity-masked cards (lashes/brows), whose solid card
    /// geometry would put rectangular bumps on the outline — the shape the user sees exists only
    /// in a texture this material-less pass doesn't sample. Translucent shells (a cornea) ARE
    /// drawn: a selected translucent object still has a silhouette.
    void recordSilhouette(VkCommandBuffer cmd, VkPipelineLayout layout, const glm::mat4& viewProj,
                          uint32_t frameIndex);
    /// The OPACITY-MASKED meshes recordSilhouette leaves out, drawn through the mesh pipelines'
    /// layout by their own shape (the caller has bound ScenePipelines::outlineCutout and the
    /// camera and scene-wide sets, inside the mask pass): a selected ATTACHED model's outline —
    /// a hair fitted onto a figure is cards. Binds the pose set; nothing for a model with none.
    void recordMaskedSilhouette(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex);

    /// The meshes that must be drawn in the alpha-blended pass (Mesh::isTransparent), partitioned
    /// at construction and again when a material edit changes a mesh's transparency.
    const std::vector<const Mesh*>& transparentMeshes() const { return m_hiddenNow ? noMeshes() : m_transparentMeshes; }

    // --- THE MATERIALS TAB (2026-11-09): the zones' editable materials (materialparams.h) ---
    std::size_t meshCount() const { return m_meshes.size(); }
    /// About how much graphics memory the model holds — its vertex and index buffers and each
    /// distinct texture image with its mips. An estimate (no allocator is asked): what a deleted
    /// model kept for Undo is weighed by (VulkanWindow's vulkanwindow_models.cpp).
    std::size_t approximateGpuBytes() const;
    const Mesh& mesh(std::size_t i) const { return m_meshes[i]; }
    /// Every triangle of the OPAQUE meshes (not Mesh::isTransparent) as uploaded — the bind, in
    /// the model's own space — three corners each: what a wearable fitted onto this figure counts
    /// as blocking light in its occlusion bake (aobaker.h; ModelImportService::uploadModelData).
    /// With @p outward, each triangle's OUTWARD normal too (its corners' normals, summed): which
    /// side of her skin is in her — a ray leaving it from that side started inside her.
    std::vector<glm::vec3> opaqueBindTriangles(std::vector<glm::vec3>* outward = nullptr) const;
    /// The key a project's material override addresses mesh @p i by: its zone name, or "#i" for
    /// an unnamed zone (an MTL without names).
    std::string zoneKey(std::size_t i) const;
    /// Replaces mesh @p i's material values (Mesh::setMaterial), re-partitioning the meshes if its
    /// transparency changed. True if anything changed; bumps materialRevision().
    bool setMeshMaterial(std::size_t i, const MaterialParams& params);
    /// Every mesh's material values in mesh order (an undo snapshot), and their re-application.
    std::vector<MaterialParams> captureMaterials() const;
    void applyMaterials(const std::vector<MaterialParams>& materials);
    /// One zone's departure from the import (the .pss document's `materials` block): its key, its
    /// values, and the texture slots whose source differs from the import's — (slot name, source;
    /// "" = cleared). materialOverrides() lists every zone that differs; applyMaterialOverride is
    /// the VALUES' inverse — every zone with key @p zone takes @p params (true if one did); the
    /// slots come back through the window's applySlotSource.
    struct MaterialOverride {
        std::string                                      zone;
        MaterialParams                                   params;
        std::vector<std::pair<std::string, std::string>> textures;
        /// WHICH of the zones with this key it is, in mesh order (0 = the first). Two zones of one
        /// model can share a name — a figure's eye moisture and the one her eyelashes bring — and
        /// a key alone cannot tell them apart.
        int                                              occurrence = 0;
    };
    std::vector<MaterialOverride> materialOverrides() const;
    /// (@p named: the values of @p params that count — the keys the override's file named,
    /// ProjectMaterial::named. Every other value stays as the zone has it: a project saved by a
    /// build that did not know a value yet says nothing of it, and the zone keeps the import's.
    /// Null: every value of @p params. @p occurrence: the n-th zone with key @p zone alone
    /// (MaterialOverride::occurrence); -1, every zone with the key — a project file does not say.)
    bool applyMaterialOverride(const std::string& zone, const MaterialParams& params, const std::vector<std::string>* named = nullptr,
                               int occurrence = -1);
    /// The meshes with key @p zone — the @p occurrence-th alone, or every one for -1.
    std::vector<std::size_t> zoneMeshes(const std::string& zone, int occurrence = -1) const;
    /// THE TEXTURE SLOTS: replaces slot @p map of mesh @p i (Mesh::setSlotImage — the caller has
    /// derived @p gpuImage and waited for the device), re-partitioning the meshes if the cutout
    /// changed the mesh's transparency; bumps materialRevision(). False for a bad index.
    bool setMeshTexture(std::size_t i, MaterialMap map, const std::shared_ptr<const DecodedImage>& plain, int channel,
                        const std::shared_ptr<const DecodedImage>& gpuImage, const std::string& source);
    /// THE CARTOON MAPS (scene/toonmap.h, Mesh::setToonMap): binds @p map as the cartoon map of
    /// every mesh whose base color binding shows @p source and that is (@p eye) or is not a
    /// surface of an eyeball — the zones of one map share the texture. THE CALLER HAS WAITED FOR
    /// THE DEVICE. Returns how many meshes took it.
    int setToonMap(const std::shared_ptr<const DecodedImage>& source, bool eye, const std::shared_ptr<const DecodedImage>& map, std::int64_t key);
    /// WHAT THE EYE MAP @p source HOLDS WHERE, as this model's zones say (toonmap.h): the UV
    /// triangles of its eye surfaces that draw from @p source and name their part (Mesh::eyePart)
    /// rasterized into a mask — the pupil over the iris over the white. Empty where no such zone
    /// draws from the image (one zone for the whole eyeball), or where a zone's own UV transform
    /// is in the way.
    ToonEyeParts eyePartsOf(const std::shared_ptr<const DecodedImage>& source) const;
    /// How many of the model's meshes are surfaces of an eyeball (Mesh::isEyeSurface).
    int eyeSurfaceCount() const;
    /// THE OVERLAYS (materialoverlay.h): replaces mesh @p i's stack (the values; the caller
    /// rebinds the slots the stack is painted into); bumps materialRevision(). True if it changed.
    bool setMeshOverlays(std::size_t i, const std::vector<MaterialOverlay>& overlays);
    /// Mesh @p i's metalness as BAKED into its bound parameter map for the Metallic value
    /// @p scalar (Mesh::setMetalBaked; negative = not baked); bumps materialRevision().
    void setMeshMetalBaked(std::size_t i, float scalar);
    /// Mesh @p i's record of the Flip Normal value its bound normal image's overlays were painted
    /// for (Mesh::setNormalFlipBaked; -1 = none).
    void setMeshNormalFlipBaked(std::size_t i, int flip);
    /// The zones an overlay on mesh @p i is painted on: @p i and every other mesh imported with
    /// the same base-color map, in mesh order (MaterialView::overlayZones).
    std::vector<int> overlayZones(std::size_t i) const;
    /// Bumped by every material change — the cheap "has anything changed" the frame notify reads.
    std::uint64_t materialRevision() const { return m_materialRevision; }

    /// THE SMOOTHING (import/smoothnormals.h): true while a zone's material asks for another
    /// smoothing than its geometry has (a value set through setMeshMaterial — the tab, a linked
    /// zone, undo, Reset, a project).
    bool smoothingPending() const;
    /// Brings the geometry in line: the zones that are to be smooth by angle are computed again
    /// from their FILE geometry — together, a surface being smoothed across its zones, so a zone
    /// whose own setting did not move may still come out different — and uploaded where they
    /// changed; a zone that is to be as imported gets its file geometry back. New device buffers:
    /// THE CALLER HAS WAITED FOR THE DEVICE. True if any geometry changed (materialRevision()
    /// is bumped: a render engine's scene is another one).
    bool applySmoothing();

    /// The world-space point a transparent @p mesh (one of this model's) sorts by: its bind
    /// centroid carried by its weight-dominant joint's CURRENT skin transform, through the model
    /// transform. A bind centroid alone mis-orders posed shells — a figure lying on its back
    /// after a hip drag has its eye shells' bind centroids nowhere near their posed order — and
    /// the dominant joint's rigid motion is exact for the near-single-joint shells that layer.
    glm::vec3 posedCentroid(const Mesh& mesh) const;

    /// The model's world-space AABB with its bind box where it was IMPORTED: the local bounds
    /// through the model transform, unioned with a posed figure's live joint positions plus a
    /// flesh margin. Returns false when the model has no geometry bounds. Exact for a static
    /// model (a splat scene's box: eyeInsideSplatBox); for a figure that has been moved in her
    /// pose it spans where she was and where she is — use posedBounds for "where is she".
    bool worldBounds(glm::vec3& outMin, glm::vec3& outMax) const;
    /// WHERE THE MODEL IS, as posed: for a figure the bind box carried by her root's (the hips')
    /// skin transform, then the model transform — so it goes and turns with her when she is
    /// moved, grounded, walked or laid down — unioned with her live joints plus the flesh
    /// margin, as worldBounds. The same box as worldBounds for a static model and for a figure
    /// whose root is at bind. What a light is aimed at, what Frame Selected frames
    /// (Scene::subjectBounds / framingBounds) and what the key light's shadow frustum is fitted
    /// around (ShadowPass::fit). False without geometry bounds.
    bool posedBounds(glm::vec3& outMin, glm::vec3& outMax) const;

    /// The model matrix (owned by the armature — IK, picking, and grounding all need it).
    const glm::mat4& transform() const { return m_armature.transform(); }

    /// The file this model was imported from (the .pss document references its figures by this
    /// path). Empty for a model added without one.
    const std::string& sourcePath() const { return m_sourcePath; }
    void setSourcePath(std::string path) { m_sourcePath = std::move(path); }

    // ---- the Scene panel's outline (sceneoutline.h; the window keeps these: vulkanwindow_outline.cpp)
    /// The name the Scene panel lists it under (given when the model first appears there, from
    /// its file's name; the user may change it). Empty until then.
    const std::string& displayName() const { return m_displayName; }
    void setDisplayName(std::string name) { m_displayName = std::move(name); }
    /// Its place in the outline and its OWN two visibility switches; whether the outline has
    /// given it a place yet (a model just imported has none until the window's next look).
    const OutlineSlot& outlineSlot() const { return m_outlineSlot; }
    void setOutlineSlot(const OutlineSlot& slot) { m_outlineSlot = slot; m_outlinePlaced = true; }
    bool outlinePlaced() const { return m_outlinePlaced; }
    /// Whether it is HIDDEN, all told (its own switch, a collection above it, or — a hair — its
    /// figure): in the viewport, and in a render. Hidden in the viewport it is drawn in no pass,
    /// casts no shadow, and no click or pick finds it; hidden in a render it is left out of one.
    /// @p forRender says which of the two the passes read NOW (Scene::setDrawForRender: a
    /// Cartoon render and a render's splat layers are drawn by the viewport's own passes).
    void setHidden(bool inViewport, bool inRender, bool forRender) {
        m_hiddenViewport = inViewport;
        m_hiddenRender = inRender;
        m_hiddenNow = forRender ? inRender : inViewport;
    }
    void setDrawForRender(bool forRender) { m_hiddenNow = forRender ? m_hiddenRender : m_hiddenViewport; }
    bool hiddenInViewport() const { return m_hiddenViewport; }
    bool hiddenInRender() const { return m_hiddenRender; }
    bool hiddenNow() const { return m_hiddenNow; }
    /// Whether a click in the viewport PASSES OVER it though it is drawn (the Scene panel's third
    /// switch, all told: its own, its collection's, or — a hair — its figure's). Its row in the
    /// panel selects it all the same, and selected it is posed and edited as ever.
    void setUnselectable(bool unselectable) { m_unselectable = unselectable; }
    bool unselectable() const { return m_unselectable; }
    /// No click, hover or pick in the viewport finds it: hidden there, or not selectable.
    bool unpickable() const { return m_hiddenViewport || m_unselectable; }

    /// Whether this model has a skeleton (a posable figure — or a model attached to one, whose
    /// skeleton follows hers: isFigure tells the two apart).
    bool hasSkeleton() const { return m_armature.hasSkeleton(); }
    /// A POSABLE FIGURE: a skeleton of its own, attached to no one.
    bool isFigure() const { return hasSkeleton() && !m_attached; }
    /// Whether the model was made ATTACHED to a figure (a hair fitted onto her) — for good: a model
    /// whose figure has gone is still no figure.
    bool isAttached() const { return m_attached; }
    /// The figure it is attached to (null for one attached to none, or whose figure has gone).
    const Model* attachedTo() const { return m_attachedTo; }
    /// The models attached to this figure, in the order they were attached.
    const std::vector<Model*>& attachments() const { return m_attachments; }
    /// THE SHADE OF WHAT IS FITTED ONTO HER (2026-12-18): her skin's baked occlusion times how open
    /// it is to the light the models attached to her block (Mesh::setOcclusionFactor) — a scalp
    /// under a head of hair, a forehead under a fringe, lie in its shade as they do in a render,
    /// where her own bake (made before the hair was there) had them in the open. Only for the skin
    /// that RIDES HER HEAD — the head, the face rig and the neck chain, by each vertex's share of
    /// them: a lock hangs from the head, and a shoulder that moves under it on another bone would
    /// carry a bind's shade where the lock no longer is. Read from each attached model's shade
    /// (shadeOf, made when it was attached), the product where several are; a mesh of hers whose
    /// geometry has changed since (the smoothing) is passed over. New vertex buffers where it
    /// changes: THE CALLER HAS WAITED FOR THE DEVICE (Scene::addModel / removeModel, applySmoothing).
    /// POSESTUDIO_HAIR_NO_SKIN_SHADE=1 leaves her skin as her own bake has it (the A/B).
    void refreshAttachmentOcclusion();
    /// AN ATTACHED MODEL'S OCCLUSION FOLLOWS ITS CUT-OUTS (2026-12-23). A hair's baked occlusion —
    /// its own, and its shade on her — is made when it is fitted, from its cards' masks as its
    /// file has them. Some hairstyles' files carry no masks at all: a material preset applied
    /// afterwards gives every card its shape, and until this day the bake stood as made for
    /// SOLID quads (a black shade across her forehead) — or, for a hairstyle past the bake's
    /// size limit, for nothing. occlusionStale(): this model is attached and what its meshes
    /// block light with (which are solid, which are cards and by which mask, read where) is no
    /// longer what its occlusion was baked for — or it was never baked at all (a hairstyle past
    /// the import bake's size limit, aobaker.h: left for after it is shown).
    /// THE BAKE IS IN THREE STEPS, so that its rays — seconds on a hairstyle, most of a minute
    /// on a very dense one — can be cast OFF THE GUI THREAD: beginOcclusionBake() snapshots what
    /// the rays read (the meshes as they stand with their masks, her opaque triangles, her skin
    /// that rides the head); runOcclusionBake() casts them and touches NO Model (any thread; it
    /// may be cancelled); applyOcclusionBake() takes the result — this model's vertex occlusion,
    /// its shade on her — if the model still is what the snapshot was taken of (its key and its
    /// meshes' and hers' geometry), else drops it: THE CALLER HAS WAITED FOR THE DEVICE
    /// (Scene::applyOcclusionBake). rebakeOcclusion() is the three in a row (a scripted run's,
    /// before a shot: Scene::syncAttachedOcclusion). False if nothing was applied.
    /// POSESTUDIO_HAIR_NO_REBAKE=1 leaves the occlusion as the fit made it (the A/B).
    using OcclusionBake = ModelOcclusionBake;
    friend struct ModelOcclusionBake;
    bool occlusionStale() const;
    std::shared_ptr<OcclusionBake> beginOcclusionBake() const;
    static void runOcclusionBake(OcclusionBake& bake, const std::atomic<bool>* cancel = nullptr);
    bool applyOcclusionBake(const OcclusionBake& bake);
    /// Whether @p bake was taken of this model as its cut-outs still stand (a bake under way for
    /// cut-outs that have changed since is not worth finishing).
    bool occlusionBakeCurrent(const OcclusionBake& bake) const;
    /// What this model's meshes block light with, as text: it changes when a bake is to be made
    /// again (the window waits until it has stood a moment).
    std::string occlusionWants() const { return occlusionKey(); }
    bool rebakeOcclusion();
    /// A number no other Model of the process has had (a pending bake names its model by it: an
    /// address may be another model's by the time the bake lands).
    std::uint64_t serial() const { return m_serial; }
    /// What a wearable fitted onto this figure needs of her (her base cage and its morphs, her
    /// bones, her scale and floor shift: FigureFitBasis), kept from her import — null for a model
    /// that takes none (not a figure of the native format).
    const std::shared_ptr<const FigureFitBasis>& fitBasis() const { return m_fitBasis; }

    // --- Posing-UI support (world-space skeleton for overlay/picking + interactive rotation) ---
    std::size_t      boneCount() const { return m_armature.boneCount(); }
    /// Current world-space position of each joint (updated whenever the pose changes).
    const glm::vec3& boneWorldPosition(std::size_t i) const { return m_armature.boneWorldPosition(i); }
    int              boneParent(std::size_t i) const { return m_armature.boneParent(i); }

    int  selectedBone() const { return m_armature.selectedBone(); }
    /// The joint the selection highlight shows (Armature::highlightBone: the selected joint, the
    /// user's through a landing bounce).
    int  highlightBone() const { return m_armature.highlightBone(); }
    /// The runtime skeleton, read-only (diagnostics: the scripted posing test reads joint
    /// positions, channels and the rig's step count from it).
    const Armature& armature() const { return m_armature; }
    void setSelectedBone(int index) { m_armature.setSelectedBone(index); }
    /// Bone @p index itself (Armature::selectBoneExact: the Scene panel's rows).
    void selectBoneExact(int index) { m_armature.selectBoneExact(index); }
    // THE GROUP (Armature::makeGroupPrimary): several joints dragged together.
    bool makeGroupPrimary(int index) { return m_armature.makeGroupPrimary(index); }
    bool removeFromGroup(int index) { return m_armature.removeFromGroup(index); }
    bool inGroup(int index) const { return m_armature.inGroup(index); }
    const std::vector<int>& groupBones() const { return m_armature.groupBones(); }
    void restoreSelection(int primary, const std::vector<int>& secondaries) { m_armature.restoreSelection(primary, secondaries); }
    /// What bone @p index is to the posing UI (Armature::boneClass: a joint of the body, a bone of
    /// the face rig — which selects the head — or a finger's or a toe's joint).
    BoneClass boneClass(int index) { return m_armature.boneClass(index); }
    /// The selected joint's highlight twin (a bend bone's twist child and vice versa; see
    /// Armature), or -1 — the second joint the selected-part highlight tints.
    int selectedHighlightTwin() const { return m_armature.selectedHighlightTwin(); }
    /// THE HOVER HIGHLIGHT's joint (Armature::setHoverBone): -1 = none. True when it changed.
    bool setHoverBone(int bone) { return m_armature.setHoverBone(bone); }
    int  hoverBone() const { return m_armature.hoverBone(); }
    /// What selecting @p bone would select (Armature::posingBone: the head for a bone of the face
    /// rig, the hand or the foot for a carpal) — built rig or not, without selecting anything.
    int posingBoneOf(int bone) { return m_armature.posingBone(bone); }
    /// Selects the bone named @p name (diagnostics / the IK benchmark); its index, or -1.
    int selectBoneByName(const std::string& name) { return m_armature.selectBoneByName(name); }
    /// Adds @p deltaEulerDegrees to the selected bone's accumulated rotation and re-poses it.
    void nudgeSelectedBone(const glm::vec3& deltaEulerDegrees) {
        m_armature.nudgeSelectedBone(deltaEulerDegrees);
    }
    /// Turns one of a joint's transform dials (Armature::setJointDial; the dial itself is read off
    /// armature()). The correctives follow at the next recorded frame, like any pose change.
    bool setJointDial(const JointDial& dial, float value) { return m_armature.setJointDial(dial, value); }

    // --- Full-body IK (scene/ik/, driven through the armature): drag a joint, the body follows ---
    bool beginIkDrag(IkScope scope = IkScope::Body) { return m_armature.beginIkDrag(scope); }
    void setIkGrabPoint(int bone, const glm::vec3& worldPoint) { m_armature.setIkGrabPoint(bone, worldPoint); }
    glm::vec3 ikGrabPointWorld() const { return m_armature.ikGrabPointWorld(); }
    void setIkGrabOnSegment(int bone, float share) { m_armature.setIkGrabOnSegment(bone, share); }
    bool dragIkTo(const glm::vec3& targetWorld) { return m_armature.dragIkTo(targetWorld); }
    bool settleIkTick() { return m_armature.settleIkTick(); }
    /// Ends the FBIK drag (the solved pose stays; the caller refreshes the correctives).
    void endIkDrag() { m_armature.endIkDrag(); }
    // --- The landing bounce (see Armature): the Ground button's fall, landed on her feet ---
    bool beginLandingBounce(float impactSpeed) { return m_armature.beginLandingBounce(impactSpeed); }
    bool landingBounceTick(float seconds) { return m_armature.landingBounceTick(seconds); }
    // THE HANGING FEET COME DOWN FLAT (Armature::beginHangFeetLanding): the Ground button's fall.
    bool beginHangFeetLanding() { return m_armature.beginHangFeetLanding(); }
    bool poseHangFeet(float hang) { return m_armature.poseHangFeet(hang, -1.0e9f); } // (no floor: the window measures the drop itself)
    bool poseHangFeetForFall(float remaining, float total) { return m_armature.poseHangFeetForFall(remaining, total); }
    void endHangFeetLanding() { m_armature.endHangFeetLanding(); }
    // THE SOFT BREASTS (Armature::tickSoftBody): the fall's and the settings' hooks.
    bool  tickSoftBody(float dt) { return m_armature.tickSoftBody(dt); }
    void  settleSoftBody() { m_armature.settleSoftBody(); }
    bool  softBodyMoving() const { return m_armature.softBodyMoving(); }
    void  primeSoftBody() { m_armature.primeSoftBody(); }
    bool  applySoftBodySettings() { return m_armature.applySoftBodySettings(); } ///< (Armature::applySoftBodySettings)
    float breastSwingDeg(int side) const { return m_armature.breastSwingDeg(side); }
    float breastHangMm(int side) const { return m_armature.breastHangMm(side); }
    float breastSideMm(int side) const { return m_armature.breastSideMm(side); }
    float breastUpMm(int side) const { return m_armature.breastUpMm(side); }
    float buttockMoveMm(int side) const { return m_armature.buttockMoveMm(side); }
    float thighMoveMm(int side) const { return m_armature.thighMoveMm(side); }
    // THE FIGURE'S PLACE AND HEADING (the Properties tab's Transform group): pose edits like a dial's.
    void setFigurePosition(const glm::vec3& world) { m_armature.setFigurePosition(world); refreshCorrectives(); }
    void setFigureRotationDeg(const glm::vec3& turnTipTilt) { m_armature.setFigureRotationDeg(turnTipTilt); refreshCorrectives(); }
    /// A FIGURE'S SCALE (2026-12-30; the Properties tab's Scale row, one value for all three axes):
    /// the model transform's uniform scale (Armature::setFigureScale), about the point between her
    /// soles — her hips' place across the floor, her lowest point's height — so she grows from
    /// where she stands. Her soft body and her hair come to rest at the new size. False when
    /// nothing changed.
    bool  setFigureScale(float scale);
    float figureScale() const { return m_armature.modelScale(); }
    /// Ends the bounce: the pose she landed in, exactly, and its correctives.
    void endLandingBounce() {
        m_armature.endLandingBounce();
        refreshCorrectives();
    }
    // --- User joint pins (see Armature) ---
    bool togglePinSelectedBone() { return m_armature.togglePinSelectedBone(); }
    bool isBonePinned(std::size_t index) const { return m_armature.isBonePinned(index); }
    bool selectedBonePinned() const { return m_armature.selectedBonePinned(); }
    bool hasPinnedBones() const { return m_armature.hasPinnedBones(); }
    void unpinAllBones() { m_armature.unpinAllBones(); }
    // JOINED PINS — joints pinned to each other (Armature::pinBonesTogether) — and their PIN
    // POINTS, where on the body each end is attached (Armature::setJoinedPinPoint).
    const std::vector<Armature::JoinedPin>& joinedPins() const { return m_armature.joinedPins(); }
    int selectionJoinState() const { return m_armature.selectionJoinState(); }
    int togglePinSelectionTogether() { return m_armature.togglePinSelectionTogether(); }
    bool removeJoinedPin(std::size_t pin) { return m_armature.removeJoinedPin(pin); }
    glm::vec3 joinedPinPointWorld(std::size_t pin, int end) const { return m_armature.joinedPinPointWorld(pin, end); }
    bool setJoinedPinPoint(std::size_t pin, int end, int bone, const glm::vec3& worldPoint) {
        return m_armature.setJoinedPinPoint(pin, end, bone, worldPoint);
    }
    bool setJoinedPinPointIn(std::size_t pin, int end, int entryBone, int exitBone, const glm::vec3& worldPoint) {
        return m_armature.setJoinedPinPointIn(pin, end, entryBone, exitBone, worldPoint);
    }
    bool setJoinedPinPointOnSegment(std::size_t pin, int end, int bone, float share) {
        return m_armature.setJoinedPinPointOnSegment(pin, end, bone, share);
    }
    bool resetJoinedPinPoint(std::size_t pin, int end) { return m_armature.resetJoinedPinPoint(pin, end); }
    // --- Pose utilities (see Armature): reset / mirror. The correctives follow at the next
    // recorded frame like any pose change; the caller's finalizePose is the settled-pose hook.
    bool resetSelectedBone(bool subtree) {
        return m_armature.resetBone(m_armature.selectedBone(), subtree);
    }
    void resetPose() { m_armature.resetPose(); }
    void mirrorPose() { m_armature.mirrorPose(); }
    bool mirrorSelectedLimb() {
        return m_armature.mirrorSubtreeToOpposite(m_armature.selectedBone());
    }
    /// The rig's CONTACT pins (ground-detected, not user pins) while an IK drag is active — for
    /// the overlay's "which feet are planted" markers. Empty outside a drag.
    std::vector<int> activeContactPins() const { return m_armature.activeContactPins(); }

    /// Captures the current pose as (bone name, Euler degrees) for each non-rest joint, plus the
    /// @trans:/@pin: rows (see Armature::capturePose) — the undo/pose-file snapshot.
    std::vector<std::pair<std::string, glm::vec3>> capturePose() const {
        return m_armature.capturePose();
    }
    /// Resets to bind pose, then applies @p pose (bone name -> Euler degrees; unknown bones
    /// ignored) and re-evaluates the corrective weights for the restored pose (the GPU blends
    /// them at the next recorded frame).
    void applyPose(const std::vector<std::pair<std::string, glm::vec3>>& pose);

    /// Sets the model's transform matrix (the armature owns it — IK, picking, and grounding all
    /// read it) and recomputes the skin data. The .pss load path restores a saved TRS through it.
    void setTransform(const glm::mat4& transform);
    /// A STATIC model's (turn, tip, tilt) as the Properties tab last showed or set them: the
    /// branch its orientation is read back on (Scene's decomposeStaticTransform), so a Tip carried
    /// past 90 reads on instead of flipping the other two by 180.
    glm::vec3 staticRotationShown() const { return m_staticRotationShown; }
    /// (A reader's bookkeeping, not a change of the model: const, on a mutable member.)
    void setStaticRotationShown(const glm::vec3& turnTipTilt) const { m_staticRotationShown = turnTipTilt; }
    /// Re-evaluates the pose correctives' weights against the current pose now and, with
    /// POSESTUDIO_DUMP_CORRECTIVES set, prints the active ones (CorrectiveSet::refresh). The
    /// explicit "pose settled" hook (Scene::finalizePose, applyPose, the figure's place); every
    /// recorded frame re-evaluates them from the live pose anyway, so a drag tracks without it.
    void refreshCorrectives() { m_correctives.refresh(m_armature); }

    /// Tests @p ray (world space) against the model's box: a static model's local bind AABB
    /// through the model matrix, a POSED figure's world-space box of its live joints plus a flesh
    /// margin. On a hit, writes the entry distance (a world-space ray parameter, so values are
    /// comparable across models) to @p tOut and returns true. Box-level precision — enough to
    /// pick which imported object the cursor is over.
    bool intersectRay(const Ray& ray, float& tOut) const;
    /// The FIRST point of the CURRENT pose's SKIN along @p ray (world) and the joint that weighs
    /// most on the skin there — what a click is ON (GroundSampler::pickSurface; the opaque meshes
    /// only) — and, in @p mesh when given, the mesh (material zone) the hit is on. A STATIC model's
    /// surface is cast through its transform (its samples are kept up to a triangle cap); its
    /// hit has no joint, and @p bone is -1. False for a ray that misses or a model without
    /// samples.
    bool pickSurface(const Ray& ray, float& tOut, glm::vec3& hitWorld, int& bone, int* mesh = nullptr) const;
    /// pickSurface's hit and how deep the body is under it (GroundSampler::pickSurfaceSpan): the
    /// distances at which @p ray enters the skin and leaves what it entered, and the joint that
    /// weighs most on the skin at the entry. A figure's question (a pin point dragged over her).
    bool pickSurfaceSpan(const Ray& ray, float& tIn, float& tOut, int& bone, int* exitBone = nullptr) const;
    /// What a click's ray meets of a model (pickExact). Distances are the world's, along the
    /// ray's unit direction: comparable across models.
    struct ModelHit {
        /// The first of the model's surface along the ray: a triangle of any kind (a see-through
        /// one included: hair cards, lashes, glass), or where a splat scene's opacity gathers.
        float t = std::numeric_limits<float>::max();
        /// The first of it that HIDES what is behind it — an opaque triangle; a splat scene where
        /// its opacity along the ray reaches a half — or the largest float: nothing of it does.
        float tSolid = std::numeric_limits<float>::max();
        /// A splat scene fainter than a half under the cursor: on it, but only just — any other
        /// surface under the cursor is what the click means.
        bool faint = false;
        /// The mesh (material zone) of the first triangle along the ray, of either kind — what the
        /// Materials tab shows after a click on a hair's cards (Scene::selectZoneAt); -1 for a
        /// splat scene.
        int mesh = -1;
    };
    /// WHETHER THE CURSOR IS ON THIS MODEL ITSELF — its surface, not its box — and where along
    /// @p ray (world): a figure's or a prop's triangles (GroundSampler::pickAnySurface), a
    /// Gaussian splat scene's opacity under the cursor (SplatCloud::pick). False for a ray that
    /// misses the surface, for a splat scene the eye stands INSIDE (an environment is not what
    /// a click in it means: intersectRay's rule), and for a model that keeps no surface to cast
    /// against (a static mesh past the triangle cap): that one is picked by its box alone, as
    /// ever (Scene::pickModel).
    bool pickExact(const Ray& ray, ModelHit& hit) const;

    /// One mesh of the model AS POSED, in world space — what the vertex stage makes of it
    /// (mesh.vert: the pose correctives and soft-body fields blended into the bind mesh, then the
    /// dual-quaternion or linear skin, then the model transform), computed on the CPU for a
    /// RENDER ENGINE. Per vertex: position, unit normal, UV and the UV tangent with its
    /// handedness (w = 0 where none was baked); the indices are the mesh's own.
    /// (The struct itself is posedmesh.h's, free of Vulkan: scene/meshdisplace.h works on it.)
    using PosedMesh = ::pose::PosedMesh;
    /// Fills @p out with mesh @p i as the pose stands (the corrective weights are re-evaluated
    /// first). False for a bad index or a model without meshes.
    bool bakePosedMesh(std::size_t i, PosedMesh& out);
    /// THE DENT (breastdent.h): re-reads the breasts' drawn skin against the limbs' when the pose
    /// has moved since it was last read (each recorded frame does: uploadJointsIfDirty), so that
    /// a render's bake and the scripts' metrics see the dent of the pose as it stands.
    void updateBreastDent();
    /// FOLD CONTACT's measure (foldcontactfields.cpp): how far the two segments of the armature's
    /// fold @p fold (a knee, an elbow) stand inside each other in the pose AS IT IS DRAWN — the
    /// skin posed by bakePosedMesh, the contact fields in — its depth, the volume shared and the
    /// area. All zero for a fold with no baked region. The scripts' `foldoverlap.<bone>`. With
    /// @p bare, the same pose measured WITHOUT the contact fields (their weights read 0 for the
    /// measure and are put back): what the two segments share where nothing presses them apart —
    /// the scripts' `foldbare.<bone>`, and the base of `foldresolved.<bone>`.
    foldcontact::Report foldOverlap(int fold, bool bare = false);

    /// The world height of the CURRENT pose's lowest point (GroundSampler::lowestY): positive =
    /// hovering that far above the floor, negative = sunk into it. False when there is no
    /// geometry to measure. The viewport animates the ground button's drop from this and
    /// applies it through translateY.
    bool groundGap(float& lowestY) const;
    /// The world height of THE HAIR's lowest point as drawn (GroundSampler::hairLowestY). False
    /// for a model with no hair joints.
    bool hairLowestY(float& lowestY) const;
    /// THE DIMENSIONS of the model as it is posed (the Properties tab's Dimensions group, a
    /// FIGURE's): its extent along each of @p axes (three unit directions, world space; her own
    /// lateral, up and forward), in metres, of the posed surface less her HAIR (Mesh::isHair:
    /// hair hangs, and is no part of how big she is — a fitted hairstyle is a model of its own).
    /// False without samples.
    bool posedDimensions(const glm::vec3 axes[3], float out[3]) const;
    /// HOW TALL THE FIGURE STANDS (metres): her bind pose's height — the top of her head less
    /// her soles, her hair left out — as a person's height is measured, whatever her pose. Read
    /// once from the meshes and kept. 0 for a model with no mesh.
    float standingHeight() const;
    /// The local-space box over every mesh vertex (a splat scene's: its centres), as imported —
    /// the size a static model's Dimensions read, times its scale. False without geometry.
    bool localBounds(glm::vec3& outMin, glm::vec3& outMax) const {
        outMin = m_boundsMin;
        outMax = m_boundsMax;
        return m_hasBounds;
    }
    /// Moves the model by @p dy along world Y (the animated ground drop applies its per-frame fall
    /// increments through this): a FIGURE in her pose — the root's pose translation, so the drop is
    /// a pose edit (Armature::shiftPoseY) — a static model by its transform.
    void translateY(float dy) { m_armature.shiftPoseY(dy); }

private:
    mutable glm::vec3 m_staticRotationShown{0.0f};

    /// Which of the model's meshes a record path draws.
    enum class MeshFilter { Opaque, All, NotMasked };

    /// The constructor's last step: the per-frame-slot joint and material buffers and the set-2
    /// descriptors over them and the correctives' buffers (m_meshes, m_jointCount and the
    /// corrective buffers exist by then).
    void createPoseBuffers(VulkanContext& context, VkDescriptorSetLayout poseSetLayout);

    /// Rebuilds m_opaqueMeshes / m_transparentMeshes from Mesh::isTransparent (at construction,
    /// and after a material edit moved a mesh across).
    void repartitionMeshes();

    /// The shaded record paths (recordOpaque / recordWire / recordDepthFill): binds the pose set
    /// at index 2 and draws the filtered meshes as @p kind through Mesh::record.
    void recordShaded(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex,
                      MeshDrawKind kind, MeshFilter filter, bool highlight = true);
    /// The position-only record paths (recordShadow / recordSilhouette): binds the pose set at
    /// index 0, pushes (@p viewProj, model) once for every mesh, and draws the filtered meshes'
    /// geometry alone (Mesh::recordDepth).
    void recordPositionOnly(VkCommandBuffer cmd, VkPipelineLayout layout, const glm::mat4& viewProj,
                            uint32_t frameIndex, MeshFilter filter);

    /// worldBounds / posedBounds: the bind box's corners through @p boxToWorld, unioned with a
    /// figure's live joints plus the flesh margin.
    bool boundsThrough(const glm::mat4& boxToWorld, glm::vec3& outMin, glm::vec3& outMax) const;
    /// The bind box through @p boxToWorld (its 8 corners), with no joints: an attached model's
    /// bounds (its joints are hers), padded by the reach of its hair.
    bool boxThrough(const glm::mat4& boxToWorld, glm::vec3& outMin, glm::vec3& outMax) const;
    /// The world AABB of the posed joints, with no margin (the caller has a skeleton: with no
    /// bones the box comes back inverted). A bone the figure's root does not carry (the figure
    /// node above the hips) is counted where the root's motion takes it, so the box is where
    /// the figure IS after she has been moved in her pose.
    void jointWorldBox(glm::vec3& lo, glm::vec3& hi) const;
    /// Whether @p ray starts inside a splat scene's world box — an environment the camera stands
    /// in, which no click is on (intersectRay, pickExact). False for a model that is none.
    bool eyeInsideSplatBox(const Ray& ray) const;

    /// Uploads the armature's skin data into frame slot @p frameIndex's joint buffer if that slot
    /// hasn't seen the current Armature::skinVersion yet, and likewise the pose-corrective
    /// weights (CorrectiveSet::uploadIfDirty).
    void uploadJointsIfDirty(uint32_t frameIndex);
    /// Copies every mesh's packed material (Mesh::gpu) into frame slot @p frameIndex's material
    /// buffer if that slot hasn't seen the current materialRevision() yet (set 2 binding 3).
    void uploadMaterialsIfDirty(uint32_t frameIndex);

    // Declared before the meshes and pose sets whose descriptors it owns, so it is destroyed
    // after them; RAII so a throwing constructor step (a mesh upload, a descriptor allocation)
    // can't leak it. Sized to one set-1 per mesh + one set-2 per frame slot.
    UniqueDescriptorPool     m_descriptorPool;
    std::vector<Mesh>        m_meshes;
    // The meshes partitioned by Mesh::isTransparent (pointers into m_meshes, which never
    // reallocates after construction), so the record paths don't re-test every mesh every frame:
    // at construction, and again whenever a material or texture-slot edit moves a mesh across
    // (repartitionMeshes).
    std::vector<const Mesh*> m_opaqueMeshes;
    std::vector<const Mesh*> m_transparentMeshes;
    mutable float            m_standingHeight = -1.0f; // standingHeight()'s cache (-1 = not read yet)
    /// posedDimensions()'s last answer and what it was measured for (the pose's skin version, the
    /// model transform, the axes): the Properties tab reads it four times a second, and a skin
    /// pass a read would be wasted on a pose that has not moved.
    struct DimensionsCache {
        bool          filled = false;
        std::uint64_t skinVersion = 0;
        glm::mat4     transform{0.0f};
        glm::vec3     axes[3]{};
        bool          ok = false;
        float         size[3]{};
    };
    mutable DimensionsCache  m_dimensionsCache;
    glm::vec3                m_boundsMin{0.0f}; // local-space AABB over all mesh vertices
    glm::vec3                m_boundsMax{0.0f};
    bool                     m_hasBounds = false;

    // The skeleton + pose + pins + IK (and the model transform) — see armature.h.
    Armature                 m_armature;

    std::string              m_sourcePath; // the import source file (the .pss document's reference)
    std::string              m_displayName;          // the Scene panel's name for it (see displayName)
    OutlineSlot              m_outlineSlot;          // its place and own switches in the outline
    bool                     m_outlinePlaced = false;
    bool                     m_hiddenViewport = false; // hidden, all told (see setHidden)
    bool                     m_hiddenRender = false;
    bool                     m_hiddenNow = false;      // the one the passes read
    bool                     m_unselectable = false;   // a click passes over it (see setUnselectable)
    bool                     m_null = false;           // a null: nothing to draw (see isNull)
    bool                     m_backdrop = false;       // scenery the scene stands in (see isBackdrop)
    float                    m_floorLift = 0.0f;       // how far over the floor its lowest surface is meant to stand (groundGap)
    static const std::vector<const Mesh*>& noMeshes() {
        static const std::vector<const Mesh*> none;
        return none;
    }
    // AN ATTACHED MODEL'S LINKS (the file comment): the figure it is attached to and, for a figure,
    // the models attached to her — both cleared when either is destroyed (~Model) — and whether it
    // was made attached (isAttached, kept for good).
    Model*                   m_attachedTo = nullptr;
    std::vector<Model*>      m_attachments;
    bool                     m_attached = false;
    // THE SHADE IT CASTS ON HER (an attached model's; refreshAttachmentOcclusion): how open each of
    // her vertices that ride the head is to the light this model blocks, per mesh of hers (empty:
    // none it reaches), with the geometry of each it was made for (Mesh::geometryRevision).
    struct ShadeOnFigure {
        std::vector<std::vector<float>> open;
        std::vector<std::uint32_t>      revision;
    };
    ShadeOnFigure            m_shadeOnFigure;
    /// What this attached model's meshes block light with, as text (occlusionStale): per mesh
    /// solid / a card with its mask's identity and placement / neither.
    std::string occlusionKey() const;
    std::string              m_occlusionBakedFor;
    /// What @p wearable — a model being attached to this figure, its textures decoded — casts on
    /// her skin that rides the head (aobaker.h: makeAoCaster, aoOpenness). In three steps, as the
    /// occlusion bake is (beginOcclusionBake): shadeProbe() reads her skin that rides the head —
    /// its points welded, the edges between them — on the GUI thread; shadeOpenness() casts the
    /// rays and smooths the result over her skin, touching no Model; shadeFrom() files it per
    /// mesh of hers, passing over a mesh whose geometry is no longer the probe's.
    struct ShadeProbe {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> refs; // (mesh, vertex) of each probe
        std::vector<glm::vec3>                               positions;
        std::vector<glm::vec3>                               normals;
        std::vector<std::uint32_t>                           point;  // each probe's welded point
        std::size_t                                          points = 0;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> edges;  // between welded points
        std::vector<std::size_t>                             vertexCounts; // per mesh of hers
        std::vector<std::uint32_t>                           revisions;    // ... its geometry's
    };
    ShadeOnFigure shadeOf(const ModelData& wearable);
    ShadeProbe    shadeProbe();
    static std::vector<float> shadeOpenness(const ShadeProbe& probe, const ModelData& wearable, std::size_t mostTriangles);
    ShadeOnFigure shadeFrom(const ShadeProbe& probe, const std::vector<float>& open) const;
    static std::uint64_t nextSerial();
    std::uint64_t            m_serial = nextSerial();
    /// Which of her bones ride the head: the head, every bone below it (the face rig) and the
    /// neck chain up to it (empty: no head found, or no skeleton).
    std::vector<char> bonesRidingHead();
    // What a wearable fitted onto her needs (fitBasis), and THE HEAD'S SKIN (modelhair.h:
    // headSkinOf) — what a hair fitted onto her grows from and lies on, kept where one can be.
    std::shared_ptr<const FigureFitBasis> m_fitBasis;
    std::vector<glm::vec3>   m_headSkin;
    std::uint64_t            m_materialRevision = 0; // see materialRevision()
    SlotUploads              m_slotUploads;          // the texture slots' shared uploads (weak: see mesh.h)
    std::unique_ptr<SplatCloud> m_splats;    // a Gaussian splat scene's cloud (splatcloud.h); null for a mesh model

    // Skinning upload: the armature's dual quaternions (see Armature::skinDualQuats) reach the
    // GPU through a storage buffer (set 2) bound per draw — ONE PER FRAME IN FLIGHT: interactive
    // posing rewrites the data at 60 Hz, and a single shared buffer was overwritten while a
    // still-executing frame READ it — vertices skinned by half-updated matrices streaked into
    // momentary exploded-geometry artifacts (and the same torn frame corrupted the shadow
    // pass). At record time this frame slot's fence has been waited on, so writing ITS buffer
    // can never race the GPU.
    std::array<VulkanBuffer, kMaxFramesInFlight>    m_jointBuffers;
    std::array<VkDescriptorSet, kMaxFramesInFlight> m_jointSets{}; // set 2; from m_descriptorPool
    std::array<std::uint64_t, kMaxFramesInFlight>   m_jointUploaded{}; // last skin version per slot
    // THE MATERIAL BUFFER: every mesh's MaterialGpu per frame slot (binding 3 of the pose set),
    // rewritten when a slot is behind m_materialRevision (uploadMaterialsIfDirty).
    std::array<VulkanBuffer, kMaxFramesInFlight>    m_materialBuffers;
    std::array<std::uint64_t, kMaxFramesInFlight>   m_materialUploaded{}; // materialRevision + 1 last written per slot
    // The joint buffer's SECOND HALF: per joint, whether its flesh is lit WITH the selection
    // (Armature::highlightedWithSelection — the face rig under a selected head, the group's
    // members), as the .x of one more entry per joint; written per slot when the selection
    // changes (the key is the selected bone + 2 under the group's version, so that 0 — the
    // array's initial value — is "never written").
    std::array<std::uint64_t, kMaxFramesInFlight>   m_highlightUploaded{};
    uint32_t                                        m_jointCount = 1;
    bool                                            m_linearSkinning = false; ///< MeshData::linearSkinning: the joint buffer's second half, entry 0's .y.

    // Pose correctives, blended on the GPU (set 2 bindings 1 + 2 — see correctiveset.h).
    CorrectiveSet            m_correctives;
    BreastDent               m_breastDent; // THE DENT's vertices and reading (its values ride m_correctives' dent buffers)
    // FOLD CONTACT: each baked fold's skin (foldcontactfields.h), for foldOverlap.
    std::vector<FoldRegion>  m_foldRegions;
    // The surface on the CPU: the ground button's samples and the picks' triangles (a static
    // model's too, up to a triangle cap — see groundsampler.h).
    GroundSampler            m_ground;
};

} // namespace pose

#endif // MODEL_H
