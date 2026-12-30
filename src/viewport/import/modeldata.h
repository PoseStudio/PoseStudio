// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file modeldata.h
 * @brief The format-neutral CPU-side geometry every model importer produces and the renderer
 *        consumes — a Model made of per-material Meshes.
 *
 * This is the contract between the import/ subsystem and scene/: the readers (import/obj/ behind
 * import/meshimporter.h; the rigged-character readers import/fbx/, gltf/ and usd/; the figure
 * service's FigureData conversion) fill a ModelData; the Qt-facing decode layer
 * (viewport/texturedecode.h: decodeModelTextures) decodes its textures; Scene turns it into
 * device buffers (scene/mesh.h). Pure data + std + GLM — no Qt and no Vulkan (the pipelines'
 * description of the vertex layout is scene/vertexlayout.h) — so importers stay trivially testable
 * and the type carries no format identity of its own.
 */

#ifndef MODELDATA_H
#define MODELDATA_H

#include "decodedimage.h" // DecodedImage, DecodedImagePtr: a texture slot's decoded image
#include "vertex.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pose {

struct FigureFitBasis; // (figure/figuredata.h: a ModelData only carries it)

/// Where one of a mesh's texture maps comes from. An importer sets exactly one of these (or
/// neither, for a slot without a map): an external file that lives on disk (a Wavefront .mtl's
/// map_Kd, resolved to an absolute path), or encoded image bytes embedded inside the model file
/// itself (e.g. a texture packed into a .glb). The Qt layer decodes whichever is present via
/// QImage, so the Qt-free renderer never needs an image codec regardless of how the source arrived.
struct TextureSource {
    std::string path; ///< Resolved external file; empty if embedded/none.
    /// Embedded encoded image bytes (PNG/JPEG/…); null (or empty) if path/none. SHARED: an image
    /// a model file carries inside itself is ONE buffer, however many slots of however many
    /// materials sample it — the readers hand it out through TextureFinder::embedded — so a
    /// slot costs a pointer where it cost a copy of the image (a GLB character's atlas, megabytes
    /// of PNG, was copied once per material slot of every primitive), and the decode layer knows
    /// two slots name one image by their pointing at one buffer.
    std::shared_ptr<const std::vector<uint8_t>> encoded;

    bool empty() const { return path.empty() && (!encoded || encoded->empty()); }
};

// (A slot's DECODED image — DecodedImage, DecodedImagePtr — is decodedimage.h's: what handles
// images alone includes that file, not this one.)

/// One material group (zone) of an imported model: a self-contained triangle mesh and its material
/// as the file gives it — the canonical material's values (scene/materialparams.h has the model)
/// and, per texture slot, where the map comes from and, once the decode layer has run, its image.
struct MeshData {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;
    /// THE SMOOTHING (import/smoothnormals.h). A reader sets normalsGenerated where the file had
    /// NO normals and it made its own. The import's applyImportSmoothing then decides: a mesh
    /// whose file brings no smoothing of its own gets smoothByAngle set, its `vertices` /
    /// `indices` replaced by the smoothed geometry, and the FILE's geometry kept in fileVertices /
    /// fileIndices (what the Materials tab's "as imported" puts back; the two index lists run
    /// corner for corner). Empty file lists = `vertices` IS the file's geometry.
    bool                  normalsGenerated = false;
    bool                  smoothByAngle = false;
    float                 smoothAngle = 60.0f;
    std::vector<Vertex>   fileVertices;
    std::vector<uint32_t> fileIndices;
    /// The material zone's name as the file has it ("Torso", a glTF material's name, an MTL
    /// material's): what the Materials tab lists and a project's material overrides are keyed
    /// by. Empty = unnamed (the tab shows "Zone N").
    std::string           name;
    /// The WEARABLE this zone came from (its file): a zone of a hair preset fitted onto a native
    /// figure (FigureImporter::loadWearable — hair, today, which modelhair.h reads as hair whatever
    /// the zone is called). Empty for every other zone.
    std::string           wearable;
    /// The scene node of the native FIGURE this zone came with, its `id` and its `name`
    /// (FigureMesh::figureNode): a figure's own zones carry hers, a follower's merged zones its
    /// own. What a hierarchical material preset addresses a zone by. Empty for every other format.
    std::string           figureNode;
    std::string           figureNodeName;
    /// A wearable's zone that lies ON her skin, a hair cap (FigureMesh::coversSkin, THE COVER in
    /// import/figure/wearablecover.h): kept a margin clear of her skin and skinned as her skin under
    /// it is. Read by the scripts' cover metrics. False for every other zone.
    bool                  coversSkin = false;
    // Material diffuse color when present, else this default for geometry with no material/texture:
    // a light neutral grey, hex #D1D1D1. Stored LINEAR (sRGB->linear of 209/209/209) because the lit
    // fragment output is hardware-encoded to the sRGB swapchain — so a fully-lit surface reads as
    // exactly #D1D1D1 on screen. Same convention as the renderer's clear-color note.
    glm::vec3             baseColor{0.6376f, 0.6376f, 0.6376f};

    // Diffuse texture source (an external path or embedded bytes; see TextureSource). The Qt layer
    // (decodeModelTextures, viewport/texturedecode.h) decodes each unique source ONCE into a shared
    // DecodedImage so the Qt-free renderer never needs an image codec. Null image => untextured.
    // When hasOpacityMask is set, the image's alpha channel carries the baked opacity mask.
    TextureSource         diffuse;
    DecodedImagePtr       diffuseImage;
    /// THE TEXTURE SLOTS' plain images (2026-11-09; set by the decode layer, kept by the Mesh for
    /// the Materials tab's replacements): the base-color map's plain decode (no cutout baked),
    /// the cutout mask (its gray in every channel), the roughness and metalness maps' plain
    /// decodes (their channels are roughnessChannel / metalnessChannel). Null = none.
    DecodedImagePtr       diffusePlainImage;
    DecodedImagePtr       opacityMaskImage;
    DecodedImagePtr       roughnessPlainImage;
    DecodedImagePtr       metalnessPlainImage;
    /// A bump map CARRIED BESIDE a normal map (`normal` is then the normal map, normalMode 1), and
    /// an sRGB emission map — two more of the canonical material's slots (set 1 bindings 6 / 7).
    TextureSource         bumpMap;
    DecodedImagePtr       bumpImage;
    float                 bumpStrength = 1.0f;
    TextureSource         emissionMap;
    DecodedImagePtr       emissionImage;
    /// The STORED-ONLY maps (no binding; the Materials tab shows them, a renderer will read them):
    /// a grayscale map multiplying Diffuse Roughness.
    TextureSource         diffuseRoughnessMap;
    DecodedImagePtr       diffuseRoughnessImage;
    /// The top coat's maps (stored-only): weight, color (sRGB), roughness, reflectivity, and the
    /// coat's own bump / normal map with its strength.
    TextureSource         coatWeightMap;
    DecodedImagePtr       coatWeightImage;
    TextureSource         coatColorMap;
    DecodedImagePtr       coatColorImage;
    TextureSource         coatRoughnessMap;
    DecodedImagePtr       coatRoughnessImage;
    TextureSource         coatReflectivityMap;
    DecodedImagePtr       coatReflectivityImage;
    TextureSource         coatBumpMap;
    DecodedImagePtr       coatBumpImage;
    float                 coatBumpStrength = 1.0f;
    /// The translucency WEIGHT map (stored-only; the Translucency slot is the color map, whose
    /// luminance the viewport uses as the weight — a weight map alone is also read into it).
    TextureSource         translucencyWeightMap;
    DecodedImagePtr       translucencyWeightImage;
    /// The Specular section's maps (stored-only): the reflection's tint, the anisotropy and its
    /// rotation, the broad lobe's roughness and the lobe ratio.
    TextureSource         specularColorSlotMap;
    DecodedImagePtr       specularColorSlotImage;
    TextureSource         anisotropyMap;
    DecodedImagePtr       anisotropyImage;
    TextureSource         anisotropyRotationMap;
    DecodedImagePtr       anisotropyRotationImage;
    TextureSource         lobe2RoughnessMap;
    DecodedImagePtr       lobe2RoughnessImage;
    TextureSource         lobeRatioMap;
    DecodedImagePtr       lobeRatioImage;

    // Detail (surface) map: a tangent-space normal map or a grayscale bump/height map, selected by
    // normalMode. Decoded like the diffuse map, but uploaded as a LINEAR texture (it's data, not
    // color). Null => flat shading. normalMode: 0 none, 1 tangent-space normal, 2 grayscale bump.
    TextureSource         normal;
    DecodedImagePtr       normalImage;
    int                   normalMode   = 0;
    float                 normalStrength = 1.0f; ///< Authored detail-map strength (scales the perturbation).

    // Opacity (cutout) mask: a grayscale image whose texels modulate this mesh's opacity (lash and
    // brow cards, older generations' eye shells). Not uploaded as its own texture: the decode layer
    // bakes it into the diffuse map's ALPHA channel (the shader already samples the diffuse, so the
    // mask rides along for free) and sets hasOpacityMask, which routes the mesh to the alpha-blended
    // transparent pass even when the scalar opacity is 1 (a lash card's scalar is 1 — its shape
    // exists only in the mask).
    TextureSource         opacityMask;
    bool                  hasOpacityMask = false; // set by the decode layer once the bake succeeds
    /// Blend the skin LINEARLY (the rig was authored for linear blend skinning: every FBX export
    /// seen) instead of by dual quaternions (the native figures' authoring). A per-model choice,
    /// set on every mesh of the model by its importer; false for the native figures and OBJs.
    bool                  linearSkinning = false;

    // Specular parameter maps (both LINEAR, sampled .r): the roughness map multiplies the scalar
    // roughness per texel; the spec-mask map multiplies specularWeight per texel (the decode layer
    // switches specularWeight to the material's undiscounted fold when the mask decodes — see
    // specularWeightWithMap below). Null => 1x1 white fallback (scalar behaviour).
    TextureSource         roughnessMap;
    DecodedImagePtr       roughnessImage;
    /// Which channel of the roughness map carries the roughness: 0 red (the native figures' and
    /// FBX's grayscale maps), 1 green (glTF's metallic-roughness map: roughness in G, metalness
    /// in B), 2 blue. The decode layer moves it into red, which is what the shader samples.
    int                   roughnessChannel = 0;
    /// The diffuse map's own ALPHA channel is the opacity (cutout) mask — a glTF material in
    /// MASK or BLEND alpha mode, a USD material whose opacity reads the base texture's alpha.
    /// The decode layer keeps the decoded alpha and sets hasOpacityMask without a bake.
    bool                  opacityFromDiffuseAlpha = false;
    TextureSource         specMask;
    DecodedImagePtr       specMaskImage;
    /// A METALNESS map (2026-11-09): glTF's metallic-roughness texture's blue channel, an FBX or
    /// USD metalness texture, an MTL's map_Pm. It rides the roughness texture's GREEN channel —
    /// the decode layer builds one parameter image per (roughness map, metalness map) pair with
    /// the roughness in red and the metalness in green (255 where a map is absent, so the
    /// shader's per-texel multiplies are no-ops). `metalness` is the factor the texel multiplies
    /// (1 with a map and no factor).
    TextureSource         metalnessMap;
    int                   metalnessChannel = 0;
    /// A SPECULAR / GLOSSINESS source (import/specgloss.h), converted at import: the reader sets
    /// convertSpecGloss with the maps and factors of the older convention — the diffuse map is
    /// `diffuse` above with `diffuseFactor` on it, the specular color map (sRGB) and its factor,
    /// the glossiness map (a channel; glTF packs it in the specular map's alpha) and its factor —
    /// having already put the SCALAR solve into baseColor / metalness / roughness. With any of the
    /// maps present the decode layer bakes the solve per texel into a base-color map and a
    /// metalness map (and a roughness map from a glossiness map) in their place.
    bool                  convertSpecGloss = false;
    glm::vec4             diffuseFactor{1.0f};        // linear RGB × the diffuse map (the diffuse itself without one), alpha × its alpha
    TextureSource         specularColorMap;
    glm::vec3             specularColorFactor{1.0f};  // linear, × the specular map (the F0 itself untextured)
    TextureSource         glossinessMap;
    int                   glossinessChannel = 0;      // 0 red … 2 blue, 3 alpha
    float                 glossinessFactor = 1.0f;

    // Translucency map (sRGB color: the flesh-red transmitted tint, or a grayscale weight map —
    // luminance = per-region strength). White fallback = uniform.
    TextureSource         translucencyMap;
    DecodedImagePtr       translucencyImage;

    // Micro-detail (pore) normal map: LINEAR tangent-space normals tiled detailTiles× across the
    // UVs at detailWeight strength. No gutter fill (it wraps, and tiled UVs leave no gutters).
    TextureSource         detailNormalMap;
    DecodedImagePtr       detailNormalImage;
    float                 detailWeight = 0.0f;
    float                 detailTiles  = 0.0f;
    /// The detail layer's further values and maps (stored-only): the vertical tiling and the
    /// offsets, a roughness multiplier tiled with it, the weight's mask map and the multiplier's map.
    float                 detailTilesV = 0.0f;
    glm::vec2             detailOffset{0.0f};
    float                 detailRoughness = 1.0f;
    TextureSource         detailWeightMap;
    DecodedImagePtr       detailWeightImage;
    TextureSource         detailRoughnessMap;
    DecodedImagePtr       detailRoughnessImage;
    /// Displacement (stored-only; a renderer's): the height map, centimetres black-to-white, the
    /// mid level, the subdivision before displacing.
    TextureSource         displacementMap;
    DecodedImagePtr       displacementImage;
    float                 displacementStrength = 0.2f;
    float                 displacementMidLevel = 0.5f;
    float                 displacementSubdiv = 0.0f;
    /// A baked ambient-occlusion map and its weight (rendered since 2026-11-10 through the parameter
    /// map's blue, over the viewport's own per-vertex `ao`).
    TextureSource         aoMap;
    DecodedImagePtr       aoImage;
    float                 aoWeight = 1.0f;
    /// The transmission tint's map (stored-only).
    TextureSource         transmissionColorMap;
    DecodedImagePtr       transmissionColorImage;
    /// The completion batch's stored-only maps and values (2026-11-10): the transmission weight's map,
    /// the coat's anisotropy (+ rotation) with maps, the sheen's three maps, the thin film's weight
    /// and thickness maps, the UV rotation and the double-sided flag.
    TextureSource         transmissionWeightMap;
    DecodedImagePtr       transmissionWeightImage; ///< (rendered: the parameter map's alpha)
    /// THE LAYER MAP (the decode layer's buildPackedMap, 2026-11-10): the coat weight (R), the coat
    /// roughness (G), the sheen weight (B) and the thin-film thickness (A) maps packed into the one
    /// linear image the shader samples (set 1 binding 8); null without any of the four.
    DecodedImagePtr       layerMapImage;
    float                 coatAnisotropy = 0.0f;
    float                 coatAnisotropyRotation = 0.0f;
    TextureSource         coatAnisotropyMap;
    DecodedImagePtr       coatAnisotropyImage;
    TextureSource         coatAnisotropyRotationMap;
    DecodedImagePtr       coatAnisotropyRotationImage;
    TextureSource         sheenWeightMap;
    DecodedImagePtr       sheenWeightImage;
    TextureSource         sheenColorMap;
    DecodedImagePtr       sheenColorImage;
    TextureSource         sheenRoughnessMap;
    DecodedImagePtr       sheenRoughnessImage;
    TextureSource         thinFilmWeightMap;
    DecodedImagePtr       thinFilmWeightImage;
    TextureSource         thinFilmThicknessMap;
    DecodedImagePtr       thinFilmThicknessImage;
    float                 uvRotation = 0.0f;
    bool                  doubleSided = false;
    bool                  topCoatEnabled = true; ///< the native Top Coat Enable switch (the weight kept either way)

    float                 roughness = 0.7f; // 0 = mirror-smooth, 1 = fully rough (matte).
    float                 specularWeight = 1.0f; // F0 multiplier (1 = 4% dielectric; skin ~0.5).
    float                 specularWeightWithMap = 1.0f; // see the map comment above
    float                 metalness = 0.0f; // 0 dielectric … 1 metal (F0 = albedo).
    float                 lobe1Roughness = 0.7f; // dual-lobe specular; lobeRatio 1 = single lobe
    float                 lobe2Roughness = 0.7f; //   (the shader then uses `roughness` as before)
    float                 lobeRatio      = 1.0f; // lobe 1's fraction of the specular
    float                 topCoatWeight    = 0.0f;  // thin clear-coat layer (0 = none)
    float                 topCoatRoughness = 0.65f;
    float                 translucencyWeight = 0.5f; // × the translucency map's luminance
    float                 opacity   = 1.0f; // < 1 => drawn in the transparent pass, alpha-blended.
    // THE CANONICAL MATERIAL's further channels (materialparams.h, 2026-11-09): a reader fills what
    // its format carries; the rest stay at these neutral defaults.
    float                 diffuseRoughness = 0.0f;
    glm::vec3             specularColor{1.0f};
    float                 ior = 1.5f;
    float                 anisotropy = 0.0f;
    float                 anisotropyRotation = 0.0f;
    float                 transmission = 0.0f;
    glm::vec3             transmissionColor{1.0f};
    float                 transmissionDepth = 0.0f;
    float                 transmissionRoughness = -1.0f; ///< < 0: the surface's own roughness
    float                 dispersion = 0.0f;
    bool                  thinWalled = false;
    glm::vec3             subsurfaceColor{1.0f};
    float                 subsurfaceRadius = 1.0f; ///< the scattering distance, cm
    glm::vec3             subsurfaceRadiusColor{1.0f}; ///< the scattering color (SSS Color)
    float                 subsurfaceAnisotropy = 0.0f;   ///< the scattering direction, -1..1
    float                 sheen = 0.0f;
    glm::vec3             sheenColor{1.0f};
    float                 sheenRoughness = 0.5f;
    glm::vec3             coatColor{1.0f};
    float                 coatIor = 1.5f;
    float                 thinFilm = 0.0f;
    float                 thinFilmThickness = 500.0f; // nm
    float                 thinFilmIor = 1.4f;
    glm::vec3             emissionColor{1.0f};
    float                 emission = 0.0f;           // luminance factor (0 = none)
    glm::vec2             uvTiling{1.0f};
    glm::vec2             uvOffset{0.0f};

    // For pose correctives: the source *base* (pre-de-index) vertex index each render vertex
    // came from — the key that maps a corrective's base-vertex deltas onto these render vertices.
    // Parallel to `vertices`; empty for static/OBJ meshes (they have no correctives).
    std::vector<uint32_t> baseVertex;

    /// A vertex ADDED between two of the file's along a strand (the hair's rounding:
    /// scene/modelhair.h's roundHairCards): @p t of the way from vertex `a` to vertex `b`.
    struct Between {
        uint32_t a = 0;
        uint32_t b = 0;
        float    t = 0.0f;
    };
    /// The added vertices: the LAST between.size() of `vertices`, in order, each between two of the
    /// vertices before them. What is baked per vertex and runs smoothly along a strand (the
    /// occlusion) is baked for the file's vertices and blended for these: a rounded hairstyle has
    /// two or three times the vertices it was modelled with, and nothing new to say between them.
    /// Empty for every other mesh, and of no account once the geometry is replaced (fileVertices).
    std::vector<Between> between;
};

// --- Pose correctives (joint-driven corrective morphs) ----------------------------------------
// A rigged figure ships corrective shapes that fire as a function of joint rotation to fix the mesh
// crumpling at bent elbows/shoulders/hips/knees ("candy-wrapper"). Each is a sparse morph whose blend
// weight is driven by one or more joint-rotation angles through a tiny driver formula. The engine
// blends them LIVE on the GPU: at upload the Model packs every corrective's deltas into one static
// delta table (each vertex's run referenced through Vertex::correctiveRange), re-evaluates the
// weights whenever the pose moves, and the vertex shaders sum weight · delta before skinning — so a
// pose change costs a few hundred bytes of weights per frame, never a geometry re-upload.

/// One knot of a corrective's driver spline: at driver angle `x` (degrees) the weight is `y`. The
/// source authors these as TCB knots with tension/continuity/bias ~0, so the evaluator interpolates
/// them as a Catmull-Rom Hermite spline and clamps outside the knot range.
struct CorrectiveKnot {
    float x = 0.0f;
    float y = 0.0f;
};

/// One operation of a corrective formula — a tiny stack program evaluated at pose time: push a
/// driver angle or a constant, run a driver through a spline (smooth, or straight segments), and
/// multiply / add. It is all the engine evaluates; whatever else a source formula uses (a
/// reciprocal, a negation, a step spline) is folded to constants by the importer, or the
/// corrective is refused there.
struct CorrectiveOp {
    enum class Kind {
        PushRotation, ///< Push driver joint `bone`'s current Euler angle (degrees) about `axis`.
        PushConst,    ///< Push the constant `value`.
        Spline,       ///< Pop a driver value, push the spline through `knots` evaluated at it.
        Mult,         ///< Pop b, a; push a*b.
        Add           ///< Pop b, a; push a+b.
    };
    Kind                        kind  = Kind::PushConst;
    std::string                 bone;          ///< PushRotation: driver joint name.
    int                         axis  = 0;     ///< PushRotation: 0=x, 1=y, 2=z (rotation/{x,y,z}).
    float                       value = 0.0f;  ///< PushConst: the constant.
    std::vector<CorrectiveKnot> knots;         ///< Spline: driver→weight knots (ascending in x).
    bool                        linear = false; ///< Spline: straight segments (spline_linear), not the smooth spline.
};

/// One driver formula: a stack program yielding a scalar contribution.
struct CorrectiveFormula {
    std::vector<CorrectiveOp> ops;
};

/// A pose-driven corrective morph. weight = (Σ over sumFormulas) × gateScale, where gateScale folds
/// in the character/enable gates resolved to constants at import (a corrective whose gate resolved to
/// 0 — e.g. its character isn't dialed in — is dropped at import and never reaches the engine).
struct PoseCorrective {
    std::string                                 id;
    std::vector<CorrectiveFormula>              sumFormulas; ///< Summed; joint-rotation driven.
    float                                       gateScale = 1.0f;
    // The morph's own value-channel range (`channel.min/max` with `clamped: true`): the driven
    // weight clamps to it. Load-bearing for LINEAR ramp drivers — a knee-EXTENSION flexion is
    // authored as `rotation/x × -1/11` and relies on the clamp to stay 0 through the 155° of
    // FLEXION (unclamped it reached -14 and cratered the thigh).
    bool                                        clamped = false;
    float                                       clampMin = 0.0f;
    float                                       clampMax = 1.0f;
    std::vector<std::pair<uint32_t, glm::vec3>> deltas;      ///< (base-vertex index, displacement).
};

/// One skeleton joint for GPU skinning: its parent (index into ModelData::bones, -1 for the root)
/// and its rest (bind) world transform. The renderer derives inverse-bind and the per-frame skin
/// matrices from these; the mesh vertices' joint indices index into this list.
///
/// WHO FILLS WHAT: the native figure importer fills every field from the file (a figure authors
/// its frames, orders and limits). The rigged-character readers (FBX, glTF, USD) hand a bone on
/// RAW — its name, parent, bind position and tip, with `orientation`, `rotationOrder` and the
/// limits at the defaults below — and the rig standard's conformer (scene/ik/rigconformer.h)
/// then gives each bone the frame, order and limits of its role, and the drivers.
struct ModelBone {
    std::string name;              ///< Joint name (e.g. "lForearmBend") — lets callers pose by name.
    int         parent = -1;
    glm::mat4   bindGlobal{1.0f};  ///< Rest world transform (translation-only; orientation cancels).
    glm::vec3   orientation{0.0f}; ///< Rest orientation (Euler degrees) — the frame pose rotations act in.
    std::string rotationOrder = "XYZ"; ///< Order the pose Euler angles compose in.
    // Per-axis pose-rotation limits (degrees): the joint's anatomical range of motion. Only axes
    // flagged in `rotationLimited` are enforced; others rotate freely. Defaults leave every axis free,
    // so a static model / an OBJ (no skeleton) is unaffected.
    glm::vec3   rotationMin{0.0f};
    glm::vec3   rotationMax{0.0f};
    glm::bvec3  rotationLimited{false, false, false};
    /// Where the bone's TIP lies (bind world space) when the file said so — an exporter's end
    /// marker, a skinless leaf the importer left out of the skeleton: the direction of a bone with
    /// no joint below it (a single-bone toe, a fingertip). Read by the rig standard's conformer;
    /// the native figure importer leaves it unset.
    glm::vec3   tip{0.0f};
    bool        hasTip = false;
    /// A DRIVEN bone: its pose rotation is driveFactor * the driver's, channel by channel (the
    /// two share a frame and a rotation order), re-derived after every pose change — a rig's
    /// helper bone whose driver expression the file could not carry (a knee's "share" bone that
    /// takes half the bend, a twist helper that takes its share of the segment's twist). Never
    /// posed by hand or by a solve. -1: not driven (every native figure bone).
    int         drivenBy = -1;
    glm::vec3   driveFactor{0.0f};
    /// What the FILE says this bone is, as the rig standard's name for the role (`upper_arm_l`,
    /// `spine2`, `thumb1_r`) — a VRM avatar's humanoid map. The rig's role inference takes it as
    /// GIVEN over its own structural reading (RigRoles::Input::givenNames), at conform time and
    /// at run time alike; empty for a bone the file says nothing about (every bone of every
    /// other format).
    std::string roleHint;
};

/// One SPRING-BONE CHAIN the file hangs part of the model from — a VRM avatar's spring bones: the
/// bones of one strand, ROOT FIRST, each the parent of the next. The hair reads the chains that hang
/// from the head (scene/hair/: a chain is one of its guides, and the weights the file gave the
/// chain's bones say which vertices hang from it); nothing else reads them yet. The file's own
/// settings are kept as read, in its units, for what may read them later.
struct ModelSpringChain {
    std::string      name;             ///< The file's name for the spring or its group (may be empty).
    std::vector<int> bones;            ///< Model bone indices, root first; the last bone's tip ends the strand where the file marked it.
    bool             fromHead = false; ///< Its root hangs from the head: a strand of hair, a ribbon in it.
    /// A ROPE: a braid's chain in a fitted hairstyle (scene/modelhair.h's findHairRopes) — the
    /// hair its bones carry hangs from it as one body, beside the hairstyle's loose hair.
    bool             rope = false;
    float            stiffness = 1.0f;
    float            gravity = 0.0f;
    float            drag = 0.5f;
};

/// One imported model: its material groups, plus an optional skeleton. An empty `bones` list means a
/// static model — the renderer binds a single identity joint, which its vertices default to.
struct ModelData {
    std::vector<MeshData>       meshes;
    /// Set by bakeVertexAO when it baked the meshes' occlusion (false: left fully open — a model
    /// with nothing that blocks light, or one past the bake's size limit).
    bool                        occlusionBaked = false;
    /// A BACKDROP: a surface the scene stands in rather than a thing in it (a cyclorama,
    /// scene/primitives.h). The key light's shadow map is fitted round the other models and not
    /// round this one's metres (it is still drawn into the map and shaded by it).
    bool                        backdrop = false;
    /// How far the model's lowest surface is MEANT to stand over the floor (metres): a made plane
    /// or cyclorama lies a hair over the grid so that the two never fight for a pixel
    /// (primitives.h, kPrimitiveFloorLift), and the Ground button keeps it there.
    float                       floorLift = 0.0f;
    std::vector<ModelBone>      bones;
    std::vector<PoseCorrective> correctives; ///< Pose-driven corrective morphs; empty for static models.
    /// Anything the reader wants in the import log (a conversion it made, a channel it could not
    /// read) — the Qt layer prints them under the import's line, as the rigged readers' notes are.
    std::vector<std::string>    notes;
    /// The chains the file hangs strands from (a VRM avatar's spring bones); empty for every
    /// other format.
    std::vector<ModelSpringChain> springChains;
    /// What a WEARABLE fitted onto this figure later needs of it (FigureFitBasis, figuredata.h:
    /// her cage before and after her morphs, her skeleton, her units and her place on the floor) —
    /// kept by the Model (Model::fitBasis) so that a hair is fitted onto her as its own model,
    /// with no re-import of her. Set for a native figure alone; null for every other model.
    std::shared_ptr<const FigureFitBasis> fitBasis;
};

} // namespace pose

#endif // MODELDATA_H
