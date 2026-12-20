// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonlines.h
 * @brief THE CARTOON RENDERER'S LINES: the fullscreen passes that find the lines of a cartoon
 *        picture in what the scene pass recorded and blend them into the scene's color.
 *
 * The cartoon mode's scene pass (mesh.frag, frag mode 5) leaves a RECORD beside the picture — in
 * the HDR target's second attachment the view normal, a depth that runs straight across the
 * screen and a color signature, in the color's alpha a second signature. The lines are found in
 * that record, in screen space (so anything that is drawn gets them: no second set of geometry),
 * and laid over the scene's color before the bloom and the composite see it. Two FAMILIES, each
 * with a width of its own:
 *
 *   pass                shader          reads                           writes            render pass
 *   1 edge              toonedge.frag*  scene color + record (+ depth)  scratch 1         target pass
 *   2 across            toonline.frag   scratch 1                       scratch 2         target pass
 *   3 down + lay        toonline.frag   scratch 2                       THE SCENE COLOR   overlay pass
 *   4 feature           toonfeature.frag  scene color + record          scratch 1         target pass
 *   5 thin              toonthin.frag   scratch 1 + scene color         scratch 2         target pass
 *   6 across            toonline.frag   scratch 2                       scratch 1         target pass
 *   7 down + lay        toonline.frag   scratch 1                       THE SCENE COLOR   overlay pass
 *
 *   (* toonedgems.frag on a multisampled device: the outline test made per depth sample.)
 *
 * 1-3 are the OUTLINES, CREASES and TEXTURE lines; 4-7 the FEATURE lines (the eyes' openings,
 * the folds of a form, the fainter painted borders), found after the first family has been laid
 * — and skipped when that family is off. A line no wider than the band a finding pass leaves is
 * that band laid as it is: passes 2 and 6 are then skipped and 3 / 7 read the band directly.
 *
 * THE TWO RENDER PASSES. The "target pass" is the post chain's own (PostProcess::targetPass: one
 * RGBA16F attachment, overwritten, left sampleable). The OVERLAY pass is this class's: the same
 * attachment LOADED and blended over — the lines drawn into the HDR resolve itself, their
 * coverage as the blend factor, the color's alpha (the second signature, which the feature pass
 * still has to read) masked off.
 *
 * WHAT IS BORROWED. Scratch 1 is the post chain's full-resolution scratch target (the SSS blur's,
 * idle in the cartoon mode, which has no subsurface pass): its framebuffer and its descriptor
 * arrive in Sources, with the scene's three images. Scratch 2 is this class's own. So a ToonLines
 * lives beside one PostProcess and one HdrTarget, is built after them, resized after them
 * (resize() re-reads every borrowed handle) and destroyed before them.
 *
 * Sizes in Settings are in the TARGET's own pixels; the renderer scales the scene's settings
 * (toonsettings.h, "pixels of a 1080-pixel-high picture") to the target it draws
 * (VulkanRenderer's toonLinesFor). Pure Vulkan + std, no Qt.
 */

#ifndef TOONLINES_H
#define TOONLINES_H

#include "fullscreenpass.h"
#include "vulkanhandles.h"

#include <vulkan/vulkan.h>

#include <memory>
#include <vector>

namespace pose {

class VulkanContext;
class VulkanPipeline;

class ToonLines {
public:
    /// THE LINES as record() draws them (the renderer fills this from the scene's ToonSettings
    /// and the target's size). Sizes are in the TARGET's own pixels.
    struct Settings {
        float color[3] = {0.0f, 0.0f, 0.0f}; ///< linear
        float tint = 0.0f;                   ///< 0..1: how far a line takes its surface's (darkened) color
        float outline = 0.0f;                ///< 0..1 sensitivity of each kind of line; 0 = none
        float crease = 0.0f;
        float texture = 0.0f;
        float widthPx = 1.0f;                ///< the line's width
        float tapPx = 1.0f;                  ///< how far apart the neighbours compared stand: a pixel of a 1080-pixel-high picture
        float opacity = 1.0f;
        /// THE SCENE CAMERA'S DEPTH TERMS, for the outlines found in the scene's own depth buffer
        /// sample by sample (toonedge.frag, a multisampled device): the projection's [2][2] and
        /// [3][2], and — an ORTHOGRAPHIC view — one over the camera's distance (0 = perspective).
        /// From them a stored depth becomes the same "runs straight across the screen" quantity the
        /// scene pass records per pixel.
        float depthA = -1.0f;
        float depthB = -1.0f;
        float orthoScale = 0.0f;
        /// THE FEATURE LINES (toonfeature.frag / toonthin.frag): a second family with a width of its
        /// own — the eyes' openings, the folds of a form (an ear, the wing of a nose, under a breast,
        /// a navel), the fainter painted borders (lips, an areola). One sensitivity for the three
        /// (0 = none), and the size of a pixel IN THE SCENE at a distance of one (a perspective
        /// view) or at any (an orthographic one): a fold is told by its curvature per metre.
        float feature = 0.0f;
        float featureWidthPx = 1.0f;
        float pixelWorld = 0.0f;
    };

    /// What the passes read and borrow — all owned by the HdrTarget and the PostProcess this
    /// object stands beside, and re-fed by resize() whenever those rebuild their images.
    struct Sources {
        /// The scene's color (HdrTarget::resolveInfo), its alpha the record's second signature:
        /// read by the finding passes, and DRAWN INTO by the laying pass (its view is the overlay
        /// framebuffer's attachment).
        VkDescriptorImageInfo sceneColor{};
        /// The record (HdrTarget::specResolveInfo — in the cartoon mode the second attachment
        /// holds the view normal, the depth and the first signature).
        VkDescriptorImageInfo sceneRecord{};
        /// The scene's DEPTH at the context's sample count (HdrTarget::depthInfo), read sample by
        /// sample by toonedgems.frag on a multisampled device; bound and never read otherwise.
        VkDescriptorImageInfo sceneDepth{};
        /// Scratch 1, borrowed: the post chain's full-resolution scratch target
        /// (PostProcess::scratchInfo / scratchFramebuffer).
        VkDescriptorImageInfo scratch{};
        VkFramebuffer         scratchFramebuffer = VK_NULL_HANDLE;
    };

    /// The SPIR-V of the five pipelines (references into the ShaderLibrary; read during
    /// construction only). @p edge is toonedgems.frag on a multisampled device, toonedge.frag on
    /// a single-sample one — the caller picks (it knows the device).
    struct Shaders {
        const std::vector<char>& fullscreenVert;
        const std::vector<char>& edge;
        const std::vector<char>& line;
        const std::vector<char>& feature;
        const std::vector<char>& thin;
    };

    /// @param targetPass The post chain's single-attachment RGBA16F pass (PostProcess::targetPass)
    ///                   — the finding and blurring pipelines and scratch 2's framebuffer are
    ///                   built for it; it must outlive this object.
    ToonLines(VulkanContext& context, VkRenderPass targetPass, const Sources& sources, VkExtent2D extent,
              const Shaders& shaders);
    ~ToonLines(); // out of line: VulkanPipeline is incomplete here

    ToonLines(const ToonLines&) = delete;
    ToonLines& operator=(const ToonLines&) = delete;

    /// Rebuilds scratch 2, the overlay framebuffer and every descriptor set for a new size and
    /// the rebuilt sources. Call after the HdrTarget's and the PostProcess's own resize; the
    /// caller must have made the device idle.
    void resize(VkExtent2D extent, const Sources& sources);

    /// Records the lines (see the file comment's table): found in the scene pass's record,
    /// widened, and blended INTO the scene's color — so the bloom and the composite see the scene
    /// with its lines. Call right after the scene pass (and the photo pass), cartoon mode only.
    void record(VkCommandBuffer cmd, const Settings& lines);

private:
    void createTargets();
    void updateDescriptors(const Sources& sources);
    /// THE WIDTH of a family of lines (toonline.frag): the band a finding pass left — in
    /// scratch 1 (@p bandInFirst) or in scratch 2 — widened to @p widthPx and laid over the
    /// scene's color. @p tapPx is how wide the band is.
    void layBand(VkCommandBuffer cmd, bool bandInFirst, float widthPx, float tapPx, float opacity);

    // Declaration order = reverse destruction order: the pipelines and the sets' pool go first,
    // the framebuffers before the pass they were built for.
    VulkanContext& m_context;
    VkExtent2D     m_extent{};
    VkRenderPass   m_targetPass = VK_NULL_HANDLE;     // borrowed (the post chain's)
    VkImageView    m_sceneColorView = VK_NULL_HANDLE; // borrowed: the overlay framebuffer's attachment
    VkFramebuffer  m_firstFramebuffer = VK_NULL_HANDLE; // borrowed: scratch 1's
    VkSampler      m_sampler = VK_NULL_HANDLE;        // clamp+linear, borrowed from the SamplerCache

    UniqueRenderPass  m_overlayPass; // the scene color LOADED and blended over
    ColorTarget       m_second;      // scratch 2, full resolution
    UniqueFramebuffer m_overlayFramebuffer; // the scene color's view, for the overlay pass

    // One three-sampler layout serves the four sets (toonedgems.frag reads all three bindings;
    // a set's unused bindings hold its binding-0 image again, so every declared binding is valid).
    UniqueDescriptorSetLayout m_setLayout;
    UniqueDescriptorPool      m_pool;
    VkDescriptorSet           m_edgeSet = VK_NULL_HANDLE;   // 0 = scene color, 1 = the record, 2 = the scene's depth (per sample)
    VkDescriptorSet           m_firstSet = VK_NULL_HANDLE;  // 0 = scratch 1
    VkDescriptorSet           m_secondSet = VK_NULL_HANDLE; // 0 = scratch 2
    VkDescriptorSet           m_thinSet = VK_NULL_HANDLE;   // 0 = scratch 1 (the feature lines' field), 1 = scene color

    std::unique_ptr<VulkanPipeline> m_edgePipeline;    // toonedge.frag / toonedgems.frag (target pass)
    std::unique_ptr<VulkanPipeline> m_blurPipeline;    // toonline.frag, the pass across (target pass)
    std::unique_ptr<VulkanPipeline> m_linePipeline;    // toonline.frag, the pass down: blended (overlay pass)
    std::unique_ptr<VulkanPipeline> m_featurePipeline; // toonfeature.frag (target pass)
    std::unique_ptr<VulkanPipeline> m_thinPipeline;    // toonthin.frag (target pass)
};

} // namespace pose

#endif // TOONLINES_H
