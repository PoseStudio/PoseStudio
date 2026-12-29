// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file postprocess.h
 * @brief The post-processing chain over the HDR scene target: screen-space subsurface
 *        scattering, bloom, and the fullscreen composite that tonemaps into the swapchain.
 *
 * Every pass is one fullscreen triangle (fullscreenpass.h) through fullscreen.vert, reading the
 * images of ONE descriptor set:
 *
 *   pass          shader            reads                           writes              render pass
 *   SSS across    sssblur.frag      HDR resolve (alpha = the mask)  the scratch target  target pass
 *   SSS down      sssblur.frag      scratch + the specular resolve  THE HDR RESOLVE     target pass
 *   bloom bright  bloombright.frag  HDR resolve                     bloom A (half res)  target pass
 *   bloom across  bloomblur.frag    bloom A                         bloom B (half res)  target pass
 *   bloom down    bloomblur.frag    bloom B                         bloom A             target pass
 *   composite     composite.frag    HDR resolve, bloom A, outline   the caller's image  the caller's
 *                                   mask, photo layer, 2 coverages
 *
 * THE SSS BLUR (recordSss, the PBR mode): two full-resolution masked passes, across into the
 * scratch target and down back INTO the HDR resolve, so everything downstream sees diffused
 * skin; the pass down adds the scene's separately-rendered specular back over the blur (a
 * blurred glint reads as a wet film on skin). THE BLOOM (recordBloom: the PBR mode, and the
 * cartoon renderer's Glow from a lower threshold): the classic three passes at half resolution —
 * a bright-extract with a soft threshold, then a separable Gaussian. THE COMPOSITE
 * (recordComposite) is not a pass of its own: it is ONE DRAW inside a render pass the caller has
 * begun — the swapchain's present pass, a headset eye's, a Cartoon render's picture — which adds
 * the bloom over the HDR image, applies ACES (PBR with the tonemap dial on; every other mode
 * passes through untouched, since the stylized modes author display-ready values), lays the
 * photo layer (the Gaussian splats) over the result and paints the selection outline. A second
 * composite set, the MIRROR, reads another chain's outputs: the desktop window's view of what a
 * headset sees.
 *
 * THE TARGET PASS: one single-sample RGBA16F attachment, loaded DONT_CARE (the fullscreen draw
 * overwrites every pixel) and left sampleable. It is size-agnostic, so the half-resolution bloom
 * targets, the full-resolution scratch target and a framebuffer ON the HDR resolve image all use
 * it. Resolution-dependent images and descriptors rebuild on resize(); the pass and the
 * pipelines are format-only and stay.
 *
 * THE PICTURE'S FINISH (2026-12-28): the rest of the post processing (scene/cameralook.h is the
 * design). Three more half-resolution targets — the HALATION (a second blur of the bloom's bright
 * light, recordGlow) and the picture's SMALL and LARGE blurred copies (recordDetail: what
 * clarity, texture and dehaze compare the picture with) — a color LUT as a texture of tiles
 * (setLut), and the numbers of it all in a uniform block the composite reads through a SECOND
 * descriptor set (the push block is full): one slot of a small ring per composite recorded, so
 * the composites of the frames in flight each keep their own.
 *
 * NOT HERE (each beside this chain, built on the same target pass): the cartoon renderer's LINES
 * (toonlines.h — they borrow the scratch target, which the cartoon mode's frame leaves idle) and
 * VR Mode's depth resolve (depthresolve.h). Pure Vulkan + std, no Qt.
 */

#ifndef POSTPROCESS_H
#define POSTPROCESS_H

#include "fullscreenpass.h"
#include "selectionstyle.h" // the outline's default color (kSelectionAccentLinear)
#include "vulkanbuffer.h"
#include "vulkanhandles.h"

#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

#include <initializer_list>
#include <memory>
#include <vector>

namespace pose {

class VulkanContext;
class VulkanPipeline;
class VulkanTexture;

/// THE PICTURE'S FINISH as the composite takes it (composite.frag's Finish block; the renderer
/// fills it from a CameraLook — vulkanrenderer_detail.h's lookInto): everything off by default,
/// and the composite is then the picture as it always was.
struct PostProcessFinish {
    /// THE GRADE of the finished picture's display values (cameralook.h's GradeTerms): brightness
    /// as a gamma, contrast as a power, the four tonal ranges as display shifts, saturation and
    /// vibrance, the hue's turn as a matrix (rows), the three tints as display offsets, and the
    /// color LUT's strength (the LUT itself: PostProcess::setLut).
    bool  grade = false;
    float gamma = 1.0f;
    float power = 1.0f;
    float saturation = 1.0f;
    float vibrance = 0.0f;
    float shadows = 0.0f;
    float highlights = 0.0f;
    float whites = 0.0f;
    float blacks = 0.0f;
    bool  turnsHue = false;
    float hue[9] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    float shadowTint[3] = {0.0f, 0.0f, 0.0f};
    float midtoneTint[3] = {0.0f, 0.0f, 0.0f};
    float highlightTint[3] = {0.0f, 0.0f, 0.0f};
    float lutStrength = 0.0f;
    /// THE GLOW: the bloom in a tint, and the halation added (its tint times its strength) —
    /// only for a picture whose glow passes ran (recordGlow with Glow::halation).
    bool  bloomTinted = false;
    float bloomTint[3] = {1.0f, 1.0f, 1.0f};
    bool  halation = false;
    float halationGain[3] = {0.0f, 0.0f, 0.0f};
    /// IMAGE ENHANCEMENT: sharpness and its radius; and — `details`, only for a picture whose
    /// recordDetail ran — clarity, texture and dehaze.
    bool  enhance = false;
    bool  details = false;
    float sharpness = 0.0f;
    float sharpenRadius = 1.0f;
    float clarity = 0.0f;
    float texture = 0.0f;
    float dehaze = 0.0f;
    /// THE FILM GRAIN's character (its strength and size ride in CompositeOptions::lens).
    float grainPower = 1.0f;
    bool  grainColored = false;
};

/// The composite's optional inputs (VR Mode — see VulkanRenderer::drawVrFrame): draw from the
/// MIRROR source (setMirrorSource) instead of this chain's own targets, through a crop of its
/// UV space (scale + offset — the desktop viewport shows a VR eye cropped to its own aspect),
/// and encode sRGB in the shader when the target format cannot (a UNORM headset swapchain).
/// Namespace scope because GCC refuses a nested struct with default member initializers as a
/// `= {}` default argument of its own class's member (the enclosing class is incomplete
/// there; MSVC accepts it); the class re-exports the name as PostProcess::CompositeOptions.
struct PostProcessCompositeOptions {
    bool  fromMirror = false;
    float uvScale[2] = {1.0f, 1.0f};
    float uvOffset[2] = {0.0f, 0.0f};
    bool  encodeSrgb = false;
    /// The share of the photo layer's UV space its current scale draws into
    /// (HdrTarget::photoUvScale): the layer is sampled at uv × this.
    float photoUvScale[2] = {1.0f, 1.0f};
    /// The outline mask holds a splat scene's accumulated opacity (Scene::selectedIsSplat):
    /// the outline follows its 50% contour rather than reading it as coverage.
    bool  outlineFromSplats = false;
    /// THE EDGE BLEND (HdrTarget::coverageMode, 0 = off): the chain's coverage images hold
    /// this frame's scene coverage, so the composite blends the scene's antialiased silhouette
    /// against the Gaussian splats behind it instead of against the backdrop it was resolved
    /// with (composite.frag) — 1 with the photo layer at the scene's size, 2 with it scaled
    /// down. Never with fromMirror: the mirror samples between texels.
    int   edgeMode = 0;
    /// How much of the bloom target is added (recordBloom's output; the post processing's
    /// Bloom Strength for the PBR mode — 0.35 unless the user moved it —, the
    /// cartoon renderer's Glow).
    float bloomStrength = 0.35f;
    /// THE CAMERA'S LOOK (scene/cameralook.h; the renderer fills these from a CameraLook while
    /// the viewport looks through a scene camera — never for a VR eye or the mirror): the white
    /// balance's gains on the scene's light, and the lens as composite.frag's three vec4 —
    /// (distortion k, chromatic aberration, fisheye share, fisheye source tangent), (softness,
    /// flare, 0, 0), (vignette strength, radius, softness, 0). All zero (and gains of one) = no
    /// look: the composite is then the picture as it always was.
    float whiteBalance[3] = {1.0f, 1.0f, 1.0f};
    float lens[12] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    /// THE PICTURE'S FINISH (above). Never for the mirror: it shows an eye as rendered.
    PostProcessFinish finish;
};

class PostProcess {
public:
    /// The images the chain reads — an HdrTarget's and an OutlineMask's descriptors, re-fed by
    /// resize() whenever those rebuild their images (VulkanRenderer's postSources builds one).
    struct Sources {
        /// The HDR target's resolved scene color (HdrTarget::resolveInfo). Its view is also what
        /// the SSS pass down DRAWS INTO.
        VkDescriptorImageInfo hdrResolve{};
        /// The HDR target's resolved SPECULAR (specResolveInfo) — sampled by the SSS pass down,
        /// which adds it back after diffusing (the blur must never smear glints; smeared
        /// specular reads as wet skin).
        VkDescriptorImageInfo hdrSpecResolve{};
        /// The HDR target's PHOTO LAYER (photoInfo) — the Gaussian splats, premultiplied color +
        /// coverage in the trainers' own color space, which the composite lays over the
        /// tonemapped scene.
        VkDescriptorImageInfo photo{};
        /// The HDR target's scene COVERAGE per texel of the photo layer and per pixel
        /// (coverageInfo / coverageFullInfo), read by the composite's edge blend
        /// (CompositeOptions::edgeMode).
        VkDescriptorImageInfo coverage{};
        VkDescriptorImageInfo coverageFull{};
        /// The selection-outline coverage mask (OutlineMask::descriptorInfo) the composite
        /// dilates into the outline.
        VkDescriptorImageInfo outlineMask{};
    };

    /// The SPIR-V of the chain's pipelines (references into the ShaderLibrary; read during
    /// construction only).
    struct Shaders {
        const std::vector<char>& fullscreenVert;
        const std::vector<char>& bright;    ///< bloombright.frag
        const std::vector<char>& blur;      ///< bloomblur.frag
        const std::vector<char>& composite; ///< composite.frag
        const std::vector<char>& sssBlur;   ///< sssblur.frag
    };

    /// @param compositePass The pass the composite draws through: the swapchain's single-sample
    ///                      present pass, a headset's, or a render's picture pass.
    PostProcess(VulkanContext& context, VkRenderPass compositePass, const Sources& sources, VkExtent2D extent,
                const Shaders& shaders);
    ~PostProcess(); // out of line: VulkanPipeline is incomplete here

    PostProcess(const PostProcess&) = delete;
    PostProcess& operator=(const PostProcess&) = delete;

    /// Rebuilds the bloom and scratch targets + all descriptor sets for a new size / recreated
    /// HDR target and outline mask. Caller must have made the device idle.
    void resize(VkExtent2D extent, const Sources& sources);

    /// The selection outline's color (LINEAR rgb) and opacity (0 = no outline, 1 = the color
    /// itself over the frame): Preferences → Selection, through VulkanRenderer::setSelectionStyle.
    /// Read at the next composite; nothing is rebuilt.
    void setOutlineStyle(const glm::vec3& colorLinear, float opacity);

    /// Records the screen-space subsurface scattering blur: two full-res masked passes, HDR
    /// resolve -> scratch -> back into the HDR resolve (so everything downstream — bloom, the
    /// composite — just sees the diffused image). Call right after the HDR scene pass, PBR only.
    void recordSss(VkCommandBuffer cmd);

    /// Records the bloom chain (bright -> blur across -> blur down), small render passes at half
    /// resolution. Call between the HDR scene pass and the composite's pass — the PBR mode, and
    /// the cartoon renderer's Glow. @p threshold is the luminance where the bloom starts: the
    /// post processing's for the PBR mode's linear radiance (1 by default), lower for the cartoon
    /// mode's display-referred colors. @p radius is the bloom's width as a multiple of the blur
    /// kernel's own: 1 is the one pair of blur passes the chain always ran; a wider bloom runs
    /// several pairs (util/bloompasses.h says why and how many).
    void recordBloom(VkCommandBuffer cmd, float threshold = 1.0f, float radius = 1.0f);

    /// THE GLOW's passes: the bloom, the halation, or both, off one bright extract.
    struct Glow {
        float threshold = 1.0f;      ///< the luminance where the bright light starts
        float knee = 1.0f;           ///< ... and how far above it all of it is kept (1 = the bloom as it always was)
        bool  bloom = true;          ///< blur the bright light into the bloom target
        float bloomRadius = 1.0f;    ///< as recordBloom's radius
        bool  halation = false;      ///< ... and, to a radius of its own, into the halation target
        float halationRadius = 1.0f;
    };
    /// Records the bright extract and the blurs @p glow asks for. With `bloom` false the bloom
    /// target is left holding the UNBLURRED bright light: the composite must then not add it
    /// (its @p bloom false).
    void recordGlow(VkCommandBuffer cmd, const Glow& glow);

    /// Records the picture's two blurred copies (the SMALL one a bloom pass wide, the LARGE one
    /// @p largeRadius times that — both times @p heightScale, util/bloompasses.h's rule for a
    /// picture taller than the reference) for a composite whose finish has `details`. Call after
    /// everything that changes the HDR resolve (the SSS blur, the cartoon lines) and after
    /// recordGlow (it borrows the bloom's intermediate target).
    void recordDetail(VkCommandBuffer cmd, float heightScale, float largeRadius);

    /// THE COLOR LUT: @p size cubed colors, three floats each in 0..1, the red index fastest
    /// (scene/colorlut.h's layout) — uploaded as a texture of tiles; null or a size under 2 =
    /// none. The caller must have made the device idle (the texture a frame in flight reads is
    /// replaced). A finish's lutStrength counts only while a LUT is set.
    void setLut(const float* rgb, int size);
    bool hasLut() const { return m_lutSize >= 2; }

    /// The composite's optional inputs: see PostProcessCompositeOptions above.
    using CompositeOptions = PostProcessCompositeOptions;

    /// Records the fullscreen composite draw. The caller has begun the target's render pass (the
    /// one given at construction, or one compatible with it) and set the full-extent
    /// viewport/scissor. @p tonemap applies ACES (PBR + dial on); @p bloom adds the bloom target
    /// by CompositeOptions::bloomStrength (the PBR mode's bloom or the cartoon renderer's Glow —
    /// it must match whether recordBloom ran for the picture being composited);
    /// @p outlineWidthPx > 0 paints the selection outline that wide (physical pixels) around
    /// the coverage in the outline mask — pass 0 whenever the mask pass didn't run this frame
    /// (the mask's contents are then stale).
    void recordComposite(VkCommandBuffer cmd, bool tonemap, bool bloom, float outlineWidthPx,
                         const CompositeOptions& options = {});

    /// Points the MIRROR composite (CompositeOptions::fromMirror) at another chain's outputs: its
    /// HDR resolve, its bloom target (bloomInfo()), its outline mask, its photo layer and its
    /// two coverage images — the desktop viewport's window onto what the headset sees. Kept
    /// across resize(); clearMirrorSource() drops it (call before those images are destroyed).
    void setMirrorSource(const VkDescriptorImageInfo& hdrResolve, const VkDescriptorImageInfo& bloom,
                         const VkDescriptorImageInfo& outlineMask, const VkDescriptorImageInfo& photo,
                         const VkDescriptorImageInfo& coverage, const VkDescriptorImageInfo& coverageFull);
    void clearMirrorSource();
    /// The final bloom target (sampled, SHADER_READ_ONLY after recordBloom) — a mirror source.
    VkDescriptorImageInfo bloomInfo() const;

    // --- What the cartoon lines borrow (toonlines.h) ------------------------------------------
    /// THE TARGET PASS (see the file comment): the pass any single-sample RGBA16F target beside
    /// this chain is drawn through. Format-only: it lives as long as the chain and survives
    /// resize().
    VkRenderPass targetPass() const { return m_targetPass.get(); }
    /// The full-resolution SCRATCH target — the SSS blur's intermediate, idle in every frame that
    /// records no SSS (the cartoon mode's, which uses it for its lines): the framebuffer that
    /// draws into it through targetPass(), and its sampled descriptor. Both are rebuilt by
    /// resize(): whoever borrows them re-reads them after it.
    VkFramebuffer         scratchFramebuffer() const { return m_scratch.framebuffer.get(); }
    VkDescriptorImageInfo scratchInfo() const;

private:
    void createTargets();
    void destroyTargets();
    void updateDescriptors(const Sources& sources);
    /// Writes the finish set: the uniform block's buffer and its four images (the LUT's binding
    /// holds the halation target again while no LUT is set — never read then).
    void writeFinishSet();
    /// Writes all the bindings of one of the chain's sets: binding i holds @p named[i], and the
    /// bindings not named hold the FIRST image again (see updateDescriptors for why).
    void writeSet(VkDescriptorSet set, std::initializer_list<const VkDescriptorImageInfo*> named);
    /// One pass of the chain into one of its own targets: the target pass on @p framebuffer,
    /// @p pipeline with @p set, and @p params as the push block's first vec4.
    void runTargetPass(VkCommandBuffer cmd, VkFramebuffer framebuffer, VkExtent2D extent,
                       const VulkanPipeline& pipeline, VkDescriptorSet set, const float params[4]);

    // Declaration order = reverse destruction order: the pipelines and sets go first, the
    // targets/framebuffers before the pass they were built for.
    VulkanContext& m_context;
    VkExtent2D     m_extent{};      // full resolution; bloom runs at half
    VkExtent2D     m_bloomExtent{}; // max(extent/2, 1)
    VkImageView    m_hdrResolveView = VK_NULL_HANDLE; // for the framebuffer of the SSS pass down

    UniqueRenderPass m_targetPass; // single RGBA16F attachment -> SHADER_READ_ONLY (see targetPass())
    VkSampler        m_sampler = VK_NULL_HANDLE; // clamp+linear, borrowed from the SamplerCache
    ColorTarget      m_bloomA; // bright output, then final (post blur-down) bloom
    ColorTarget      m_bloomB; // blur-across intermediate
    ColorTarget      m_halation;    // the halation: the bright light blurred to its own radius (recordGlow)
    ColorTarget      m_detailSmall; // the picture's small blurred copy (recordDetail)
    ColorTarget      m_detailLarge; // ... and its large one

    // SSS: a full-res scratch target for the pass across, and a framebuffer ON the HDR resolve
    // image so the pass down writes the diffused result back in place (the target pass is
    // reused — same format/structure, size-agnostic).
    ColorTarget       m_scratch;      // full resolution (also lent to the cartoon lines: scratchInfo())
    UniqueFramebuffer m_sssResolveFb; // targets the HDR resolve view

    // One six-sampler set layout serves every pass (a pass's unused bindings = its binding-0
    // image again, so every declared binding is valid).
    UniqueDescriptorSetLayout m_setLayout;
    UniqueDescriptorPool      m_pool;
    VkDescriptorSet           m_brightSet = VK_NULL_HANDLE;    // 0 = HDR resolve
    VkDescriptorSet           m_blurHSet = VK_NULL_HANDLE;     // 0 = bloom A
    VkDescriptorSet           m_blurVSet = VK_NULL_HANDLE;     // 0 = bloom B
    VkDescriptorSet           m_compositeSet = VK_NULL_HANDLE; // 0 = HDR resolve, 1 = bloom A, 2 = outline mask,
                                                               // 3 = photo layer, 4 = scene coverage per layer
                                                               // texel, 5 = scene coverage per pixel
    VkDescriptorSet           m_sssHSet = VK_NULL_HANDLE;      // 0 = HDR resolve
    VkDescriptorSet           m_sssVSet = VK_NULL_HANDLE;      // 0 = the scratch target, 1 = spec resolve
    VkDescriptorSet           m_mirrorSet = VK_NULL_HANDLE;    // the composite over setMirrorSource's images
    VkDescriptorSet           m_halationSet = VK_NULL_HANDLE;    // 0 = the halation target
    VkDescriptorSet           m_detailSmallSet = VK_NULL_HANDLE; // 0 = the small blurred copy
    VkDescriptorSet           m_detailLargeSet = VK_NULL_HANDLE; // 0 = the large one
    bool                      m_hasMirror = false;
    VkDescriptorImageInfo     m_mirrorInfos[6]{};              // hdr, bloom, outline, photo, the two coverages
                                                               // (re-written on resize)

    // Selection-outline color (linear rgb) and opacity, pushed to the composite: the app's
    // accent blue (kSelectionAccentLinear) in full until setOutlineStyle says otherwise — the
    // composite paints it after tonemapping and the sRGB swapchain re-encodes it exactly.
    float m_outlineColor[3] = {kSelectionAccentLinear[0], kSelectionAccentLinear[1],
                               kSelectionAccentLinear[2]};
    float m_outlineOpacity = 1.0f;

    // THE FINISH: the composite's second set — a dynamic uniform block (one slot of the ring a
    // composite) and four images — and the LUT's texture of tiles.
    UniqueDescriptorSetLayout      m_finishLayout;
    UniqueDescriptorPool           m_finishPool;
    VkDescriptorSet                m_finishSet = VK_NULL_HANDLE;
    VulkanBuffer                   m_finishBuffer; // host-mapped: kFinishSlots blocks
    uint32_t                       m_finishSlot = 0;
    std::unique_ptr<VulkanTexture> m_lut;
    int                            m_lutSize = 0;    // the cube's side (0 = no LUT)
    int                            m_lutColumns = 1; // its tiles across
    int                            m_lutRows = 1;    // ... and down

    std::unique_ptr<VulkanPipeline> m_brightPipeline; // target pass
    std::unique_ptr<VulkanPipeline> m_blurPipeline;   // target pass (direction via push constant)
    std::unique_ptr<VulkanPipeline> m_sssPipeline;    // SSS masked blur (target pass, full res)
    std::unique_ptr<VulkanPipeline> m_compositePipeline; // the caller's pass
};

} // namespace pose

#endif // POSTPROCESS_H
