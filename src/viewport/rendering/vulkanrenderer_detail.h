// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanrenderer_detail.h
 * @brief What the translation units of VulkanRenderer share: its two private nested types, the
 *        builders of a post chain's inputs, and the scene pass's begin.
 *
 * Private to the renderer's three files — vulkanrenderer.cpp (construction, the frame loop, the
 * frame graph), vulkanrenderer_vr.cpp (VR Mode) and vulkanrenderer_offscreen.cpp (the splat
 * layers and the Cartoon render); vulkanrenderer.h has the class as a whole. Nothing else
 * includes it.
 *
 * THE CHAIN OF TARGETS a scene is drawn through is always the same four objects, built in this
 * order and destroyed in the reverse: an HdrTarget (the scene pass, the photo pass), an
 * OutlineMask, a PostProcess over the two (SSS, bloom, the composite) and a ToonLines beside it
 * (the cartoon mode's lines). The renderer has three such chains — the desktop's, VR Mode's eye
 * chain and a Cartoon render's throwaway one — and postSources() / postShaders() / toonSources()
 * / toonShaders() below are the ONE place that says which image and which shader feeds which
 * input, so a new input is added once.
 */

#ifndef VULKANRENDERER_DETAIL_H
#define VULKANRENDERER_DETAIL_H

#include "vulkanrenderer.h"

#include "depthresolve.h"
#include "fullscreenpass.h"
#include "hdrtarget.h"
#include "outlinemask.h"
#include "postprocess.h"
#include "shaderlibrary.h"
#include "toonlines.h"
#include "viewportcolors.h"
#include "vulkancontext.h"

#include "bloompasses.h" // bloomHeightScale: a glow's width in a picture taller than the reference

#include <algorithm>
#include <array>
#include <cstdlib>
#include <memory>

namespace pose {

namespace rendererdetail {

/// POSESTUDIO_SPLAT_NO_EDGE=1: the composite's edge blend off (composite.frag, THE EDGE) — the
/// A/B: the scene's silhouette in front of a Gaussian splat scene as it was drawn until
/// 2026-11-12, blended with the backdrop and not with the capture behind it.
inline const bool kSplatEdgeBlend = std::getenv("POSESTUDIO_SPLAT_NO_EDGE") == nullptr;

// The outline's width is 2 logical pixels — Blender's default outline weight — scaled to
// physical pixels by the window's device pixel ratio (desktop) or the eye image's height (VR).
inline constexpr float kOutlineWidthLogicalPx = 2.0f;

/// The cartoon renderer's line finder for this device: the variant that reads the scene's depth
/// sample by sample wherever the scene is multisampled (toonedge.frag has why).
inline const char* toonEdgeShader(const VulkanContext& context) {
    return context.sampleCount() > VK_SAMPLE_COUNT_1_BIT ? "toonedgems.frag" : "toonedge.frag";
}

/// A post chain's inputs, read off the scene target and the outline mask it stands over (at
/// construction, and again after every resize of the two).
inline PostProcess::Sources postSources(const HdrTarget& hdr, const OutlineMask& outline) {
    PostProcess::Sources sources;
    sources.hdrResolve = hdr.resolveInfo();
    sources.hdrSpecResolve = hdr.specResolveInfo();
    sources.photo = hdr.photoInfo();
    sources.coverage = hdr.coverageInfo();
    sources.coverageFull = hdr.coverageFullInfo();
    sources.outlineMask = outline.descriptorInfo();
    return sources;
}

/// The post chain's shaders, by name.
inline PostProcess::Shaders postShaders(ShaderLibrary& shaders) {
    return PostProcess::Shaders{shaders.get("fullscreen.vert"), shaders.get("bloombright.frag"),
                                shaders.get("bloomblur.frag"), shaders.get("composite.frag"),
                                shaders.get("sssblur.frag")};
}

/// The cartoon lines' inputs: the scene target's color, record and depth, and the scratch
/// target they borrow from the post chain beside them (after every resize of either: both
/// rebuild the handles named here).
inline ToonLines::Sources toonSources(const HdrTarget& hdr, const PostProcess& post) {
    ToonLines::Sources sources;
    sources.sceneColor = hdr.resolveInfo();
    sources.sceneRecord = hdr.specResolveInfo();
    sources.sceneDepth = hdr.depthInfo();
    sources.scratch = post.scratchInfo();
    sources.scratchFramebuffer = post.scratchFramebuffer();
    return sources;
}

/// The cartoon lines' shaders, by name — the edge finder as this device needs it.
inline ToonLines::Shaders toonShaders(ShaderLibrary& shaders, const VulkanContext& context) {
    return ToonLines::Shaders{shaders.get("fullscreen.vert"), shaders.get(toonEdgeShader(context)),
                              shaders.get("toonline.frag"), shaders.get("toonfeature.frag"),
                              shaders.get("toonthin.frag")};
}

/// The glow passes a look asks of a picture @p height pixels high (PostProcess::recordGlow): the
/// bloom, the halation, or both, each as wide as its radius says in a picture of that height.
inline PostProcess::Glow glowOf(const CameraLook& look, float height) {
    const float       scale = bloomHeightScale(height);
    PostProcess::Glow glow;
    glow.threshold = look.bloomThreshold;
    glow.knee = std::max(look.bloomKnee, 0.01f);
    glow.bloom = look.blooms();
    glow.bloomRadius = look.bloomRadius * scale;
    glow.halation = look.halates();
    glow.halationRadius = look.halationRadius * scale;
    return glow;
}

/// THE PICTURE'S LOOK into a composite's options (CompositeOptions::whiteBalance / lens — the
/// three vec4 composite.frag reads — and CompositeOptions::finish; scene/cameralook.h).
/// @p glowRan: the picture's glow passes were recorded from this look (glowOf) — the bloom's tint
/// and the halation are added only then; @p detailRan likewise for recordDetail and the image
/// enhancement's clarity, texture and dehaze.
inline void lookInto(PostProcess::CompositeOptions& options, const CameraLook& look, bool glowRan, bool detailRan) {
    // (The exposure is a gain on the light like the white balance's: the two ride together.)
    options.whiteBalance[0] = look.whiteBalance.r * look.exposure;
    options.whiteBalance[1] = look.whiteBalance.g * look.exposure;
    options.whiteBalance[2] = look.whiteBalance.b * look.exposure;
    PostProcessFinish& finish = options.finish;
    finish = PostProcessFinish();
    if (look.grades()) {
        const GradeTerms terms = gradeTermsOf(look);
        finish.grade = true;
        finish.gamma = terms.gamma;
        finish.power = terms.power;
        finish.saturation = terms.saturation;
        finish.vibrance = terms.vibrance;
        finish.shadows = terms.shadows;
        finish.highlights = terms.highlights;
        finish.whites = terms.whites;
        finish.blacks = terms.blacks;
        finish.turnsHue = terms.turnsHue;
        for (int row = 0; row < 3; ++row) {
            for (int column = 0; column < 3; ++column) {
                finish.hue[row * 3 + column] = terms.turnsHue ? terms.hue[row][column] : (row == column ? 1.0f : 0.0f);
            }
        }
        for (int i = 0; i < 3; ++i) {
            finish.shadowTint[i] = terms.shadowTint[i];
            finish.midtoneTint[i] = terms.midtoneTint[i];
            finish.highlightTint[i] = terms.highlightTint[i];
        }
        finish.lutStrength = look.lut != nullptr ? look.lutStrength : 0.0f;
    }
    if (glowRan) {
        finish.bloomTinted = look.blooms() && look.bloomTint != glm::vec3(1.0f);
        finish.halation = look.halates();
        for (int i = 0; i < 3; ++i) {
            finish.bloomTint[i] = look.bloomTint[i];
            finish.halationGain[i] = look.halationTint[i] * look.halation;
        }
    }
    if (look.enhances()) {
        finish.details = detailRan && look.details();
        finish.sharpness = look.sharpness;
        finish.sharpenRadius = look.sharpenRadius;
        if (finish.details) {
            finish.clarity = look.clarity;
            finish.texture = look.texture;
            finish.dehaze = look.dehaze;
        }
        finish.enhance = finish.sharpness > 0.0f || finish.details;
    }
    finish.grainPower = look.grainPower;
    finish.grainColored = look.grainColored;
    options.lens[0] = look.distortion;
    options.lens[1] = look.chromatic;
    options.lens[2] = look.fisheyeShare;
    options.lens[3] = look.fisheyeSourceTan;
    options.lens[4] = look.softness;
    options.lens[5] = look.flare;
    options.lens[6] = look.grain;
    options.lens[7] = look.grainSize;
    options.lens[8] = look.vignette;
    options.lens[9] = look.vignetteRadius;
    options.lens[10] = look.vignetteSoftness;
}

/// A fence created SIGNALLED — the state of "no frame of mine is in flight" a frame slot starts in.
inline UniqueFence makeSignalledFence(VkDevice device) {
    VkFenceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    info.flags = VK_FENCE_CREATE_SIGNALED_BIT; // so the first wait doesn't block forever
    VkFence fence = VK_NULL_HANDLE;
    VK_CHECK(vkCreateFence(device, &info, nullptr, &fence));
    return UniqueFence(device, fence);
}

/// Begins @p hdr's offscreen HDR scene pass over @p extent, cleared, with the viewport set.
/// Five clear slots cover every attachment layout the HDR target uses (MSAA:
/// colorMS/depth/resolve/specMS/specResolve; single-sample: color/depth/spec). The color clears
/// to the viewport's background with alpha 0 — the HDR target's alpha is the SSS mask, and empty
/// pixels are not skin; the depth to the far plane; the SPECULAR attachments to zero (no specular
/// where nothing draws). The caller records the pass's content and ends it.
inline void beginScenePass(VkCommandBuffer cmd, const HdrTarget& hdr, VkExtent2D extent,
                           const glm::vec3& clearColor = glm::vec3(kViewportGreyLinear[0],
                                                                   kViewportGreyLinear[1],
                                                                   kViewportGreyLinear[2])) {
    std::array<VkClearValue, 5> clears{}; // (zero-initialised: the specular slots stay zero)
    clears[0].color = {{clearColor.x, clearColor.y, clearColor.z, 0.0f}};
    clears[1].depthStencil = {1.0f, 0};

    VkRenderPassBeginInfo scenePass{};
    scenePass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    scenePass.renderPass = hdr.renderPass();
    scenePass.framebuffer = hdr.framebuffer();
    scenePass.renderArea.extent = extent;
    scenePass.clearValueCount = hdr.attachmentCount();
    scenePass.pClearValues = clears.data();
    vkCmdBeginRenderPass(cmd, &scenePass, VK_SUBPASS_CONTENTS_INLINE);
    setFullViewport(cmd, extent);
}

} // namespace rendererdetail

/// The chain of targets one view of the scene is drawn through (recordScenePasses): the desktop's
/// own, VR Mode's eye chain, or a Cartoon render's throwaway one.
struct VulkanRenderer::SceneTargets {
    HdrTarget&   hdr;
    OutlineMask& outline;
    PostProcess& post;
    ToonLines&   toon;
};

/// VR Mode's targets (see beginVr): the eye-sized scene targets and post chain, the headset
/// composite's render pass (borrowed from the session), and the VR frame's own command buffer +
/// fence — one VR frame in flight, independent of the desktop frames' slots.
/// (Declaration order = reverse destruction order: the line passes and the depth resolve go
/// before the post chain and the scene target they borrow from.)
struct VulkanRenderer::VrTargets {
    VkRenderPass                 renderPass = VK_NULL_HANDLE; // the session's, over its images
    VkExtent2D                   extent{};
    bool                         encodeSrgb = false;
    bool                         reducedEffects = false; // no SSS / bloom in the eyes
    float                        outlineWidthPx = rendererdetail::kOutlineWidthLogicalPx;
    bool                         hasFrame = false;     // a stereo frame has rendered: the eye targets hold one
    bool                         lastOutlined = false; // ... with an outline mask
    bool                         lastOutlineSplat = false; // ... of a splat scene (its mask is opacity)
    float                        lastPhotoUvScale[2] = {1.0f, 1.0f}; // ... with the photo layer at this UV scale (the mirror reads the frame's own, not the scale the next frame will draw at)
    std::unique_ptr<HdrTarget>   hdr;
    std::unique_ptr<OutlineMask> outline;
    std::unique_ptr<PostProcess> post;
    std::unique_ptr<ToonLines>   toon;         // the cartoon lines over hdr + post (toonlines.h)
    std::unique_ptr<DepthResolve> depthResolve; // the eye's depth for the headset's reprojection; null = none
    VkCommandBuffer              cmd = VK_NULL_HANDLE; // from the renderer's pool
    UniqueFence                  fence;
};

} // namespace pose

#endif // VULKANRENDERER_DETAIL_H
