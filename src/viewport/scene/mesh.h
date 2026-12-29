// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file mesh.h
 * @brief GPU-resident geometry of one material group (Mesh), its material and texture slots, and
 *        the push-constant blocks the mesh shaders read.
 *
 * A Mesh owns device-local vertex + index buffers, its canonical material (materialparams.h —
 * the values as imported and as they stand, packed for the GPU into the owning Model's material
 * buffer), and its TEXTURE SLOTS (MaterialMap): per slot the plain decoded image the material
 * carries now and the one it was imported with, and the eleven sampled textures it binds
 * through its own descriptor set (set 1, MaterialBinding below) — ten the slots drive: diffuse
 * with the cutout baked into its alpha, the detail normal/bump, the parameter map — roughness,
 * metalness, ambient occlusion and transmission weight packed —, spec mask, translucency, pore
 * normal, a bump beside a normal, emission, the layer map — coat weight and roughness, sheen
 * weight, thin-film thickness — and the sheen color, each falling back to a shared 1x1 texture
 * when absent; and the CARTOON MAP of the base color map (scene/toonmap.h), the base color map
 * itself until one is made. A Model (model.h) groups the meshes of one imported file. Qt-free.
 */

#ifndef MESH_H
#define MESH_H

#include "materialparams.h" // MaterialParams / MaterialMaps / MaterialMap (the Materials tab's values and slots)
#include "shademode.h"     // CardCut: which rule cuts a masked card (isCutCard)
#include "vertex.h"         // Vertex (the CPU copy of the uploaded geometry)
#include "vulkanbuffer.h"
#include "zoneclass.h"      // ZoneClass: what the zone is to the cartoon renderer (pure std)

#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace pose {

class ImmediateBatch;
class VulkanContext;
class VulkanTexture;
struct DecodedImage;
struct MeshData;
struct TextureUploadCache; // per-model dedup of texture uploads (textureuploadcache.h)

/// A file's name without its folders (either separator): what the Materials tab shows of a path
/// — a slot's map (Mesh::slotLabel), the object's heading (Scene::materialView).
inline std::string fileBaseName(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

/// The uploads of a model's texture slots AFTER import, shared by the image they were made from:
/// the zones of one map (a figure's face, lips and ears) that are handed the same derived image —
/// the map with its overlays painted in — bind ONE texture, as they did at import
/// (TextureUploadCache is the import batch's; this is setSlotImage's). An entry is good while
/// both its image and its texture are alive: the image's address alone could be a new image's.
struct SlotUploads {
    struct Entry {
        std::weak_ptr<const DecodedImage> image;
        std::weak_ptr<VulkanTexture>      texture;
        bool                              srgb = false;
    };
    std::unordered_map<const DecodedImage*, Entry> entries;
};

/// Per-draw push-constant block for the mesh shaders. Must stay byte-identical to the
/// `push_constant` block in mesh.vert / mesh.frag: the model matrix and `meta` — x the mesh's
/// index into its model's MATERIAL BUFFER (MaterialGpu below), y the draw kind (MeshDrawKind)
/// packed with the selected joint + its highlight twin as kind + 8·(joint+1) + 8192·(twin+1),
/// z = what the cartoon renderer draws its own way: 1 a surface of an eyeball
/// (Mesh::isEyeSurface), 2 a zone outlined as a feature (isOutlinedZone), 3 lashes (isLashZone),
/// 4 a brow (isBrowZone); w = which part of the eyeball an eye surface is (Mesh::eyePart: 1 the
/// white, 2 the iris, 3 the pupil, 0 not said) —
/// see Mesh::record. The material values rode in this block until 2026-11-09, when it was full
/// (128 bytes, the guaranteed minimum); they live in the buffer now, with room to grow.
struct MeshPushConstants {
    glm::mat4 model;
    glm::vec4 meta;
};
static_assert(sizeof(MeshPushConstants) == 80, "MeshPushConstants must match mesh.vert / mesh.frag");

/// One mesh's material as the shaders read it: an entry of the model's per-frame-in-flight
/// material storage buffer (set 2 binding 3; Model::uploadMaterialsIfDirty), packed by
/// Mesh::packGpu from its MaterialParams. Must stay byte-identical to `MaterialGpu` in
/// shaders/include/material.glsl (sixteen vec4s). The first four carry the values exactly as the
/// push block used to (the packed detail mode/strength and micro-detail fields included), so the
/// shader's arithmetic is unchanged; the rest are the canonical material's further channels.
struct MaterialGpu {
    glm::vec4 baseColor;         // rgb tint; a = opacity (1 = opaque)
    glm::vec4 material;          // x roughness (ratio-blended), y normalMode packed with the detail strength
                                 //   (floor = mode, fract×8 = strength), z metalness, w specular (F0) weight
    glm::vec4 material2;         // x lobe1 roughness, y lobe2 roughness, z lobe ratio (1 = single-lobe),
                                 //   w translucency weight
    glm::vec4 material3;         // x top-coat weight (0 = none), y top-coat roughness, z the sign the
                                 //   normal map's green is read with (-1 an OpenGL map, +1 a DirectX
                                 //   one: Flip Normal), w micro-detail packed as floor(tiles) +
                                 //   fract(weight) (0 = none)
    glm::vec4 emission;          // rgb emission radiance factor (linear color × luminance), w bump strength
                                 //   (a bump map beside a normal map)
    glm::vec4 uvTransform;       // xy tiling, zw offset
    glm::vec4 specularColor;     // rgb specular tint, w anisotropy
    glm::vec4 transmission;      // x weight, y depth (stored: the viewport shader does not read it),
                                 //   z thin-walled (0/1), w index of refraction
    glm::vec4 transmissionColor; // rgb, w dispersion (stored: not read by the viewport shader)
    glm::vec4 subsurface;        // rgb color (stored: not read by the viewport shader — a render
                                 //   engine's, through renderexport), w = 1 where the mesh is HAIR
    glm::vec4 sheen;             // x weight, y roughness, z anisotropy rotation, w coat ior
    glm::vec4 sheenColor;        // rgb, w thin-film thickness
    glm::vec4 coatColor;         // rgb, w thin-film ior
    glm::vec4 extra;             // x diffuse roughness, y thin-film weight, z the ambient-occlusion
                                 //   MAP's weight, w = 1 when a bump map is bound beside the normal
                                 //   map (mesh.frag applies it)
    glm::vec4 detail;            // the detail layer's placement: xy tiling, zw offset (repeats)
    glm::vec4 extra2;            // x detail roughness multiplier, y coat anisotropy, z its rotation
                                 //   (radians), w the UV rotation (radians)
};
static_assert(sizeof(MaterialGpu) == 16 * sizeof(glm::vec4), "MaterialGpu must match material.glsl");

/// What a Mesh::record draw IS, for the shader — pushed as meta.y's low bits. Opaque/Transparent
/// select the alpha semantics (SSS mask vs blend opacity) in the lit passes; Wire is the
/// wireframe overlay (every edge in a flat grey from the UBO's wire level, through the
/// LINE-polygon-mode pipeline); DepthOnly is the hidden-line surface fill (its pipeline masks
/// every color write, so the shader returns at once — the draw exists to lay down depth); the
/// TRANSMISSION pair is a transmissive zone's two draws in the transparent pass (the frame
/// behind it multiplied by what it lets through, then its own light added; see
/// ScenePipelines::transmitMultiply / transmitAdd); the two DepthCutout kinds are a see-through
/// mesh drawn as an occluder of the splat layer.
enum class MeshDrawKind {
    Opaque = 0,
    Transparent = 1,
    Wire = 2,
    DepthOnly = 3,
    TransmitMultiply = 4,
    TransmitAdd = 5,
    DepthCutout = 6,     ///< a see-through mesh as an occluder of the splat layer, from half coverage (depthcutout.frag)
    DepthCutoutFine = 7, ///< … from a twelfth (a render's front layer)
};

/// Push-constant block for the position-only projected passes — the depth-only shadow pass and
/// the selection-outline mask pass, which share shadow.vert. Must stay byte-identical to that
/// shader's `push_constant` block (two mat4s = 128 bytes, the guaranteed push-constant minimum).
struct ShadowPushConstants {
    glm::mat4 viewProj; // the fitted light matrix (shadow) or the camera's (outline mask)
    glm::mat4 model;
};
static_assert(sizeof(ShadowPushConstants) == 128, "ShadowPushConstants must match shadow.vert");

/// The set-1 bindings (mesh.frag's samplers), in order.
enum MaterialBinding : uint32_t {
    kBindDiffuse = 0,     // sRGB base color, the cutout mask in its alpha
    kBindDetail = 1,      // the normal map (mode 1), or the bump map when there is no normal map (mode 2)
    kBindParams = 2,      // the PARAMETER map: roughness (R), metalness (G), ambient occlusion (B), transmission weight (A)
    kBindSpecMask = 3,
    kBindTranslucency = 4,
    kBindPoreNormal = 5,
    kBindBump = 6,        // a bump map CARRIED BESIDE a normal map
    kBindEmission = 7,
    kBindLayer = 8,       // the LAYER map: coat weight (R), coat roughness (G), sheen weight (B), thin-film thickness (A)
    kBindSheenColor = 9,  // sRGB sheen color map
    kBindToonColor = 10,  // sRGB CARTOON MAP of the base color map (scene/toonmap.h); the base color map itself until one is made
    kMaterialBindingCount = 11
};

/// One material group of a model: device-local vertex/index buffers, its canonical material and
/// texture slots, and its eleven texture maps bound through its own set-1 descriptor.
class Mesh {
public:
    /// @param materialSetLayout  The shared set-1 layout (Scene owns it).
    /// @param materialPool       The owning Model's pool to allocate this mesh's set from.
    /// @param fallbackDiffuse    Shared 1x1 white texture, bound when the mesh has no diffuse map.
    /// @param fallbackNormal     Shared 1x1 flat-normal texture, bound when the mesh has no detail map.
    /// @param uploads            The owning Model's texture-upload cache: meshes sharing a
    ///                           DecodedImage share one VulkanTexture (figure zones commonly sample
    ///                           the same atlas maps — uploading per mesh multiplied GPU memory and
    ///                           import time by the sharing factor).
    /// @param batch              Upload batch the mesh's buffers/textures record into (the Model
    ///                           flushes it once for all its meshes — one submit per import).
    /// @param correctiveRanges   Per-vertex packed pose-corrective ranges (Vertex::correctiveRange,
    ///                           one per data.vertices entry) the Model resolved, or nullptr when
    ///                           no corrective touches this mesh. They're stamped into the vertex
    ///                           data as it uploads — the importer's copy stays pristine.
    /// @param materialIndex      This mesh's index in the owning Model — its entry in the model's
    ///                           material buffer (pushed as meta.x).
    Mesh(VulkanContext& context, const MeshData& data, VkDescriptorSetLayout materialSetLayout,
         VkDescriptorPool materialPool, const VulkanTexture& fallbackDiffuse,
         const VulkanTexture& fallbackNormal, TextureUploadCache& uploads, ImmediateBatch& batch,
         const std::vector<uint32_t>* correctiveRanges = nullptr, uint32_t materialIndex = 0);

    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;
    Mesh(Mesh&&) noexcept = default;
    Mesh& operator=(Mesh&&) noexcept = default;

    /// Binds set 1 (this mesh's textures), pushes (model, meta), binds buffers, and draws. The
    /// caller has already bound the matching pipeline and the per-frame camera set (set 0) and
    /// the model's pose + material set (set 2). @p kind tells the shader what the draw is (alpha
    /// semantics / wire / depth fill); @p highlightJoint / @p highlightTwin (-1 = none) are the
    /// SELECTED joint and its twist partner — the vertex stage sums the vertex's skin weights on
    /// them into the highlight amount the fragment tints in the selection color.
    void record(VkCommandBuffer cmd, VkPipelineLayout layout, const glm::mat4& model,
                MeshDrawKind kind, int highlightJoint = -1, int highlightTwin = -1) const;

    /// Depth-only draw for the shadow pass: just buffers + drawIndexed — no material set, no push
    /// (the Model pushes the light matrices once for all its meshes).
    void recordDepth(VkCommandBuffer cmd) const;

    /// True if this mesh is (partly) see-through and must be drawn in the transparent pass. An
    /// opacity mask baked into the diffuse alpha makes a mesh transparent even at scalar opacity 1
    /// (a lash/brow card's shape exists only in the mask).
    bool isTransparent() const { return m_opacity < 0.999f || m_hasOpacityMask || m_transmissive; }
    /// True if the zone TRANSMITS light (a transmission weight above 0 with the layer on —
    /// glass): drawn in the transparent pass as two draws, the TransmitMultiply and TransmitAdd
    /// kinds through ScenePipelines' transmission pair (see Scene::record).
    bool isTransmissive() const { return m_transmissive; }
    /// True if the mesh's shape is (partly) defined by an opacity mask in its diffuse alpha — a
    /// lash/brow card, an older figure's eye-shell fade. Material-less passes can't honour the
    /// mask, so they skip such meshes (their solid card geometry is not the shape the user sees).
    bool hasOpacityMask() const { return m_hasOpacityMask; }
    /// The mask is a soft GRADIENT, no shape with edges (an eye's occlusion shadow, a tear line):
    /// such a zone blocks no light in the occlusion bake.
    bool softMask() const { return m_softMask; }
    /// True for a MASKED CARD — a mesh whose shape is its opacity mask (hair, lashes, brows, a
    /// leaf), whatever else its material says: hair is often exported half transparent, or as a
    /// transmitting surface, to soften it in a photoreal render. The cartoon renderer draws these
    /// as solid surfaces cut along the mask (meshcutout.frag), so they write depth and take lines
    /// — and are there at all in a line drawing; every other see-through mesh it blends as ever.
    /// NOT a card whose mask is a GRADIENT (m_softMask: an eye's occlusion shadow, a tear line, a
    /// faded hem): cut along a level, such a mask is a blot — it stays blended. And NOT an eye's
    /// CLEAR SHELL (an eye surface that transmits, or is mostly transparent: a cornea whose
    /// texture carries a mask): cut solid it is an opaque lid over the eye, showing its own
    /// photographed iris in place of the drawn eye under it — it stays the clear shell it is.
    bool isCutoutCard() const {
        return m_hasOpacityMask && !m_softMask && !(m_eyeSurface && (m_transmissive || m_opacity < 0.9f));
    }
    /// True if a masked card is CUT under @p rule — drawn solid along its mask, with depth, by
    /// meshcutout.frag (ScenePipelines::cardCutout) — and not blended: the cartoon renderer cuts
    /// every masked card (isCutoutCard); the photoreal modes cut those that do not TRANSMIT — a
    /// card exported as glass keeps the glass look its render gives it (2026-12-18).
    bool isCutCard(CardCut rule) const { return isCutoutCard() && (rule == CardCut::Cartoon || !m_transmissive); }
    /// True for a surface of an EYEBALL — the white, the iris, the pupil, the clear shells over
    /// them (the Model says which: Model's constructor, by the rig's Eye role and the zone's
    /// name). The cartoon renderer draws an eye as a drawing has it: its white is white (the
    /// cartoon map of an eye, toonmap.h), it is lit flat — no cast shadow under the lid, which
    /// under two tones is a grey eye — and its border with the lids is a feature line.
    bool isEyeSurface() const { return m_eyeSurface; }
    /// WHICH PART of the eyeball an eye surface is, where the model has a zone for each (the
    /// Model says, by the zone's name): 1 the white, 2 the iris, 3 the pupil — ToonEyeParts'
    /// constants — and 0 where it does not say (one zone for the whole eyeball, a clear shell).
    /// The cartoon renderer draws the white white and the pupil black whatever their maps paint,
    /// and takes the texels the iris zone draws from for the iris (Model::eyePartsOf): on a map
    /// that keeps the iris apart from the white, its picture alone does not say which is which.
    int  eyePart() const { return m_eyePart; }
    /// True for a zone a drawing OUTLINES as a feature of its own — lips, a nipple — where the
    /// model's materials set it apart from the skin round it (the Model says which, by the
    /// zone's name). The cartoon renderer draws a feature line along its border, as round an
    /// eye's opening; it is shaded like any surface.
    bool isOutlinedZone() const { return m_outlinedZone; }
    /// True for an eye's DRESSING: the see-through shells a photoreal eye wears beside its clear
    /// ones — the shadow the lids cast on the eyeball (an "occlusion" shell), the wet line along
    /// the lower lid (a "tear line"); the Model says which, by the zone's name. A drawn eye has
    /// neither — its white is white to the lid — so the cartoon renderer leaves them out once the
    /// picture is a cartoon (Scene::record). Also: a painted reflection's shell, and a cornea
    /// that is a masked card and not a clear shell (older figures').
    bool isEyeDressing() const { return m_eyeDressing; }
    /// True for a figure's LASHES, and for a BROW that is a mesh of its own (cards or strands;
    /// the Model says which, by the zone's name). A drawing does not draw them hair by hair: the
    /// cartoon renderer gathers a lash card's strands into one stroke along the lid and draws
    /// it in the line color, and gathers a brow into one shape of a darker shade of its own.
    bool isLashZone() const { return m_lashZone; }
    bool isBrowZone() const { return m_browZone; }
    /// WHAT THE ZONE IS TO THE CARTOON RENDERER, all six readings above at once: the owning
    /// Model classifies its zones when it is built (zoneclass.h: by the rig's Eye role and the
    /// zone's name) and tells each mesh once — BEFORE the first frame: with the class known the
    /// mesh also settles what its cartoon map is made of (a masked card has none; see toonSource).
    void setZoneClass(const zoneclass::ZoneClass& zone);

    /// The material zone's name (MeshData::name) — the Materials tab's label and a project's key.
    const std::string& name() const { return m_name; }
    /// The native figure node this zone came with, its id and its name (MeshData::figureNode):
    /// what a hierarchical material preset addresses a zone by. Empty for other formats.
    const std::string& figureNode() const { return m_figureNode; }
    const std::string& figureNodeName() const { return m_figureNodeName; }
    /// A wearable's zone that lies on her skin, a hair cap (MeshData::coversSkin: THE COVER).
    bool coversSkin() const { return m_coversSkin; }
    /// True for a zone of HAIR — the owning Model says so when it is built (THE HAIR's zones of
    /// every kind: cards, chains, and a fitted hairstyle's loose fibres and solid parts). The
    /// shader lights hair with no rim and bounds what it reflects (material.glsl's subsurface.w;
    /// mesh.frag, HAIR GLINTS ARE BOUNDED): a fibre a tenth of a millimetre wide sparkled white.
    bool isHair() const { return m_hair; }
    void setHair(bool hair);
    /// THE MATERIALS TAB: the editable material values as they stand, the values the mesh was
    /// IMPORTED with (the tab's restore target), and which maps it carries now.
    const MaterialParams& material() const { return m_material; }
    const MaterialParams& importedMaterial() const { return m_importedMaterial; }
    const MaterialMaps&   materialMaps() const { return m_maps; }
    /// Replaces the material VALUES — the texture slots are setSlotImage's, and a params' map
    /// sources are IGNORED (the mesh keeps its own): the GPU entry is repacked
    /// (the owning Model uploads it with the next frame's material buffer), and isTransparent()
    /// may change (the Model re-partitions its meshes). True if anything changed.
    bool setMaterial(const MaterialParams& params);
    /// The material as the shaders read it (the Model copies it into its material buffer).
    const MaterialGpu& gpu() const { return m_gpu; }

    // --- THE TEXTURE SLOTS (2026-11-09; the tab's Textures group) ---
    /// The plain decoded image slot @p map carries now (or @p imported: as imported) — null =
    /// none — and the channel a packed map's value rides in (roughness / metalness).
    std::shared_ptr<const DecodedImage> slotImage(MaterialMap map, bool imported = false) const;
    int                                 slotChannel(MaterialMap map, bool imported = false) const;
    /// What is bound in slot @p map, for the tab: the file's name (an import's path or a chosen
    /// file's), "embedded" for an imported image without a path, "" for none.
    std::string slotLabel(MaterialMap map) const;
    /// The mean color of the base-color map bound now, LINEAR, weighted by its alpha (1, 1, 1
    /// without one): what the Materials tab's list draws a material's ball in, times the base
    /// color. Read off a strided sample of the image and kept until another image is bound.
    glm::vec3 baseMapMean() const;
    /// The slot's file on disk: a chosen file's path, the imported map's, or "" (no map, or an
    /// embedded image). What the tab's "Open File Location" opens.
    std::string slotPath(MaterialMap map) const;
    /// Replaces slot @p map: @p plain is the new plain image (null = none) and @p channel its
    /// channel; @p gpuImage the image to UPLOAD for the binding the slot drives — derived by the
    /// caller (the base color with the cutout baked into its alpha, the roughness/metalness
    /// parameter map; the plain image itself for the rest; null = the fallback) — and @p source
    /// what the material records for the slot ("" / kImportedTexture / a path). Uploads on its
    /// own submit and rewrites this mesh's descriptor set: THE CALLER HAS WAITED FOR THE DEVICE.
    /// The detail mode follows the Normal / Bump slots, the cutout flag the Opacity slot.
    /// @p uploads (the owning Model's) lets zones handed the same @p gpuImage share one texture.
    /// A slot may bind a texture with no plain image of its own: an OVERLAY's relief or gloss on
    /// a zone without that map (a null @p plain, a non-null @p gpuImage).
    void setSlotImage(MaterialMap map, const std::shared_ptr<const DecodedImage>& plain, int channel,
                      const std::shared_ptr<const DecodedImage>& gpuImage, const std::string& source,
                      SlotUploads* uploads = nullptr);

    /// THE OVERLAYS (materialoverlay.h): replaces the zone's stack. The values only — what the
    /// slots bind follows through setSlotImage, with the stack painted into the images by the
    /// caller. True if the stack changed.
    bool setOverlays(const std::vector<MaterialOverlay>& overlays);

    /// THE OVERLAYS' METAL: the parameter map this mesh binds carries the zone's ABSOLUTE
    /// metalness — its Metallic value × its map with the overlays' metal painted on — baked for
    /// the Metallic value @p scalar; the GPU then takes the value as 1 (a map is only a share of
    /// the value, and no share of 0 is metal). Negative = not baked: the value and the map as
    /// ever. The caller re-bakes when the zone's Metallic moves off metalBaked().
    void  setMetalBaked(float scalar);
    float metalBaked() const { return m_metalBaked; }

    /// THE OVERLAYS AND THE NORMAL MAP'S CONVENTION: the normal image this mesh binds has the
    /// zone's overlays painted in FOR the Flip Normal value @p flip (1 / 0) — in the convention
    /// the map itself is in, so the reader's handling of the map rights its overlays with it.
    /// -1 = the binding does not depend on the flag (no overlay touches it). A record only: the
    /// caller binds the slot again when the zone's Flip Normal moves off it.
    void setNormalFlipBaked(int flip) { m_normalFlipBaked = flip; }
    int  normalFlipBaked() const { return m_normalFlipBaked; }

    // --- THE CARTOON MAP (scene/toonmap.h; the cartoon renderer's reading of a texture) ---
    // The base color map repainted in flat areas with sharp borders, made on the CPU by the Qt
    // layer (off the GUI thread) and bound BESIDE the base color map (kBindToonColor): mesh.frag
    // mixes the two by the Cartoon Level. Until one is made the binding shows the base color map
    // itself, so the mix is the map as painted.
    /// The image a cartoon map is to be made OF: the image the base color binding uploads (the
    /// map with the zone's overlays painted in). Null for a zone with no base color map and for
    /// a masked card (isCutoutCard: drawn by the cut-out shader, which reads the base color
    /// alone). Kept alive here for the bake — for a zone with overlays that is the composite,
    /// which nothing else holds.
    /// WHEN IT IS SETTLED: where the base color binding is set (the constructor, setSlotImage)
    /// and where the Model says what the zone is (setZoneClass). NOT when a material edit alone
    /// makes a zone a card or stops it being one — an eye's see-through surface whose Opacity is
    /// dialled across 0.9: letting go of the map there would need the descriptor set rewritten,
    /// which only the slot path does behind its device wait. Such a zone keeps what it had
    /// until its base color is next bound.
    /// WHAT THAT COSTS, in memory: nothing for a zone whose binding uploads its plain image (the
    /// slot keeps that image anyway). But a COMPOSITE — a map with overlays painted in, or an
    /// import's base color with a cutout baked into its alpha — was freed as soon as it was
    /// uploaded until the cartoon renderer came, and is now held for as long as the model is in
    /// the scene, in Cartoon Shaded or not: 4 bytes a texel, 64 MB for a 4096 x 4096 map, so a
    /// character with overlays on her four skin maps holds about 256 MB of it. Left so on
    /// purpose: letting go of it outside the cartoon mode needs a second way to get the image
    /// back when the mode is entered (the window would have to composite the zone again), and
    /// that path has not been worth its risk yet.
    const std::shared_ptr<const DecodedImage>& toonSource() const { return m_toonSource; }
    /// True if what is bound was made of toonSource() with the settings @p key (toonMapKey) —
    /// or was TRIED and came to nothing: asked again every frame, a source no map can be made of
    /// would be baked for ever.
    bool toonMapCurrent(std::int64_t key) const { return m_toonKey == key && m_toonSource != nullptr && m_toonMadeOf.lock() == m_toonSource; }
    /// Binds @p map (null: none could be made) as the cartoon map of @p source, made with
    /// @p key. Uploads on its own submit and rewrites the descriptor set: THE CALLER HAS WAITED
    /// FOR THE DEVICE. Ignored if @p source is no longer toonSource() (the base color changed
    /// while the map was being made). @p uploads lets the zones of one map share one texture.
    void setToonMap(const std::shared_ptr<const DecodedImage>& source, const std::shared_ptr<const DecodedImage>& map, std::int64_t key,
                    SlotUploads* uploads = nullptr);

    /// Bind-pose centroid (local space) — the transparent pass's back-to-front sort key, carried
    /// through the dominant joint's pose by Model::posedCentroid.
    const glm::vec3& centroid() const { return m_centroid; }
    /// THE GEOMETRY ON THE CPU, as it was uploaded (the vertices with their pose-corrective
    /// ranges stamped in) — the GPU buffers are device-local and unreadable, and a RENDER ENGINE
    /// needs the mesh itself: Model::bakePosedMesh skins these as the vertex stage does.
    const std::vector<Vertex>&   cpuVertices() const { return m_cpuVertices; }
    const std::vector<uint32_t>& cpuIndices() const { return m_cpuIndices; }

    // --- THE SMOOTHING (import/smoothnormals.h; the Materials tab's Smooth by Angle) ---
    // The material says how the zone is to be shaded (MaterialParams::smoothByAngle / smoothAngle);
    // the GEOMETRY is what is shaded so, and follows through the owning Model (applySmoothing),
    // which smooths a surface across its zones. A smoothed mesh keeps its FILE's geometry beside
    // the uploaded one: what the next angle is computed from, and what "as imported" puts back.
    /// How the uploaded geometry is shaded: by angle (and which), or as its file has it.
    bool smoothingApplied() const { return m_smoothApplied; }
    /// True while the material asks for another smoothing than the geometry has.
    bool smoothingPending() const {
        return m_material.smoothByAngle != m_smoothApplied || (m_smoothApplied && m_material.smoothAngle != m_smoothAngleApplied);
    }
    /// The mesh AS ITS FILE HAS IT: the kept file geometry while the mesh is smoothed, else the
    /// uploaded geometry itself.
    const std::vector<Vertex>&   fileVertices() const { return m_fileVertices.empty() ? m_cpuVertices : m_fileVertices; }
    const std::vector<uint32_t>& fileIndices() const { return m_fileVertices.empty() ? m_cpuIndices : m_fileIndices; }
    /// Makes the file geometry ready to smooth from or to put back: KEPT APART from the uploaded
    /// one (a copy, the first time a mesh shaded as imported is smoothed) and COMPLETE — a file
    /// geometry the import set aside before the occlusion bake has no occlusion, tangents or
    /// corrective ranges of its own; they are taken from the uploaded geometry, whose index list
    /// runs corner for corner with the file's.
    void prepareFileGeometry();
    /// Replaces the uploaded geometry with @p vertices / @p indices, smoothed by @p angle (new
    /// device buffers, each on its own submit: THE CALLER HAS WAITED FOR THE DEVICE).
    void setSmoothedGeometry(std::vector<Vertex> vertices, std::vector<uint32_t> indices, float angle);
    /// The uploaded geometry already is what @p angle gives: only the record moves.
    void markSmoothed(float angle) {
        m_smoothApplied = true;
        m_smoothAngleApplied = angle;
    }
    /// Back to the file's geometry (uploaded likewise), which is then no longer kept apart.
    void restoreFileGeometry();
    /// THE SHADE OF WHAT IS FITTED ONTO HER (Model::refreshAttachmentOcclusion): a factor on the
    /// baked occlusion, one per vertex (empty: none). The GPU's copy of the vertices is uploaded
    /// with the occlusion times the factor; the CPU's keeps the occlusion as baked. Uploaded again
    /// on its own submit when it changes: THE CALLER HAS WAITED FOR THE DEVICE. A factor of
    /// another length than the vertices is none, and the smoothing (which makes other vertices)
    /// drops it — the owning Model works it out again.
    void setOcclusionFactor(std::vector<float> factor);
    /// THE BAKED OCCLUSION, MADE AGAIN (Model::rebakeOcclusion): one value per vertex of
    /// cpuVertices() — a list of another length is ignored — uploaded with the factor above on
    /// its own submit: THE CALLER HAS WAITED FOR THE DEVICE.
    void setBakedOcclusion(const std::vector<float>& occlusion);
    const std::vector<float>& occlusionFactor() const { return m_aoFactor; }
    /// How many times the uploaded vertices have been replaced by others (the smoothing): what
    /// was worked out per vertex of an earlier geometry is told apart by it.
    std::uint32_t geometryRevision() const { return m_geometryRevision; }
    /// The joint carrying most of this mesh's summed skin weight (0 for an unskinned mesh) —
    /// whose skin transform moves the centroid with the pose for the transparency sort.
    uint32_t dominantJoint() const { return m_dominantJoint; }

private:
    /// Packs m_material into m_gpu, the shaders' view of it (and sets m_opacity, m_transmissive) — at construction
    /// from the imported values, and again by setMaterial / setSlotImage.
    void packGpu();
    /// m_normalMode from the Normal / Bump slots' textures (1 normal, 2 bump alone, 0 none).
    void refreshDetailMode();
    /// Writes every binding of m_materialSet from m_slotTexture (the fallbacks where null).
    void rebindAll();
    /// m_cpuVertices / m_cpuIndices into new device buffers (the smoothing's; the old ones go).
    void uploadGeometry();
    /// m_cpuVertices into a new vertex buffer, their occlusion times m_aoFactor where it is set.
    void uploadVertices();

    VulkanContext*       m_context = nullptr;
    const VulkanTexture* m_fallbackDiffuse = nullptr;
    const VulkanTexture* m_fallbackNormal = nullptr;

    VulkanBuffer                   m_vertexBuffer;
    VulkanBuffer                   m_indexBuffer;
    uint32_t                       m_indexCount = 0;
    std::vector<Vertex>            m_cpuVertices;       // see cpuVertices()
    std::vector<uint32_t>          m_cpuIndices;
    // THE SMOOTHING: the file's geometry while the uploaded one is smoothed (empty = the uploaded
    // geometry IS the file's), whether it has its occlusion / tangents / corrective ranges yet
    // (see prepareFileGeometry), and how the uploaded geometry is shaded.
    std::vector<Vertex>            m_fileVertices;
    std::vector<uint32_t>          m_fileIndices;
    bool                           m_fileComplete = true;
    std::vector<float>             m_aoFactor;          // see setOcclusionFactor (empty: none)
    std::uint32_t                  m_geometryRevision = 0; // see geometryRevision()
    bool                           m_smoothApplied = false;
    float                          m_smoothAngleApplied = 60.0f;
    std::string                    m_name;              // the zone's name (MeshData::name)
    std::string                    m_figureNode;        // … the figure node it came with (MeshData::figureNode)
    std::string                    m_figureNodeName;
    bool                           m_coversSkin = false; // (MeshData::coversSkin)
    bool                           m_hair = false;       // see isHair()
    MaterialParams                 m_material;          // the values as they stand (see material())
    MaterialParams                 m_importedMaterial;  // … and as imported (the restore target)
    MaterialMaps                   m_maps;              // which maps the mesh carries now
    int                            m_normalMode = 0;    // 0 none / 1 normal / 2 bump alone (see refreshDetailMode)
    glm::vec3                      m_centroid{0.0f};   // bind-pose local centroid (transparency sort)
    uint32_t                       m_dominantJoint = 0; // see dominantJoint()
    float                          m_opacity = 1.0f;
    bool                           m_hasOpacityMask = false;
    // The mask is a soft gradient, not a shape with edges (maskIsGradient, on the image the base
    // color binding uploads: the base color with the cutout in its alpha) — see isCutoutCard.
    bool                           m_softMask = false;
    bool                           m_eyeSurface = false; // see isEyeSurface()
    bool                           m_outlinedZone = false; // see isOutlinedZone()
    int                            m_eyePart = 0;          // see eyePart()
    bool                           m_eyeDressing = false;  // see isEyeDressing()
    bool                           m_lashZone = false;     // see isLashZone()
    bool                           m_browZone = false;     // see isBrowZone()
    // The IMPORT's cutout is the alpha of its base color image itself (a glTF alpha mode, a USD
    // opacity read off the diffuse map) and no Opacity slot holds it: the zone is cut out while
    // that image is its base color, and no longer once another is chosen (setSlotImage).
    bool                           m_importedAlphaCutout = false;
    bool                           m_transmissive = false; // see isTransmissive (set by packGpu)
    float                          m_metalBaked = -1.0f;   // see setMetalBaked: the Metallic value baked into the bound map, < 0 = none
    int                            m_normalFlipBaked = -1; // see setNormalFlipBaked: the Flip Normal value the bound normal image's overlays were painted for, -1 = none
    // The material as packed for the GPU (see gpu()) and this mesh's index in its model's
    // material buffer, which record() pushes.
    MaterialGpu                    m_gpu{};
    uint32_t                       m_materialIndex = 0;
    // The texture slots: the plain images now and as imported, their channels, the import's
    // file paths (the tab's labels), and per slot the UPLOADED texture it drives (BaseColor and
    // Opacity share the baked diffuse; Roughness, Metalness, AmbientOcclusion and
    // TransmissionWeight the parameter map; CoatWeight, CoatRoughness, SheenWeight and
    // ThinFilmThickness the layer map; a stored-only slot — materialMapIsRendered — has none).
    // Textures are shared_ptr: at import meshes sampling the same DecodedImage share one upload
    // (see the TextureUploadCache note on the constructor).
    std::array<std::shared_ptr<const DecodedImage>, kMaterialMapCount> m_slotPlain{};
    mutable std::weak_ptr<const DecodedImage> m_baseMeanOf; ///< The image baseMapMean() was read off …
    mutable glm::vec3                         m_baseMean{1.0f}; ///< … and what it read.
    std::array<std::shared_ptr<const DecodedImage>, kMaterialMapCount> m_importedSlotPlain{};
    std::array<int, kMaterialMapCount>                                 m_slotChannel{};
    std::array<int, kMaterialMapCount>                                 m_importedSlotChannel{};
    std::array<std::string, kMaterialMapCount>                         m_importedSlotPath{};
    std::array<std::shared_ptr<VulkanTexture>, kMaterialMapCount>      m_slotTexture{};
    // THE CARTOON MAP: what it is to be made of (toonSource), the texture bound (null: the base
    // color map stands in), and of which image and with which settings that one was made — a
    // texture made of an EARLIER image stays bound until the new one lands (the base color map
    // flashing through at every step of an overlay's scrub is worse than a map a moment old).
    // WHICH image is remembered WEAKLY, not as an address: the image may well be gone while its
    // map is still bound (that is the point of the sentence above), and a freed image's address
    // can be the next image's — a later composite allocated where the old one was would read as
    // "its map is bound" and never be given one. A weak reference that has expired equals no
    // live image, and one that has not keeps the address from being handed out again (the
    // images are make_shared blocks; SlotUploads, above, holds them the same way for the same
    // reason).
    std::shared_ptr<const DecodedImage> m_toonSource;
    std::shared_ptr<VulkanTexture>      m_toonTexture;
    std::weak_ptr<const DecodedImage>   m_toonMadeOf;     // (an identity, never read through)
    std::int64_t                        m_toonKey = -1;   // (a ToonMapKey; -1 = none)
    /// m_toonSource from the base color binding's image as it stands (see toonSource).
    void refreshToonSource(const std::shared_ptr<const DecodedImage>& boundBaseColor);
    VkDescriptorSet                m_materialSet = VK_NULL_HANDLE; // set 1; owned by the Model's pool
};

} // namespace pose

#endif // MESH_H
