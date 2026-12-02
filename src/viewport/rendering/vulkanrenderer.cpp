// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanrenderer.cpp
 * @brief Implementation of the per-frame rendering loop. See vulkanrenderer.h.
 */

#include "vulkanrenderer.h"

#include "tracedview.h"

#include <cstdlib>

#include "attachmentimage.h"
#include "hdrtarget.h"
#include "outlinemask.h"
#include "postprocess.h"
#include "renderpassbuilder.h"
#include "shaderlibrary.h"
#include "toonsettings.h"
#include "viewportcolors.h"
#include "vulkancontext.h"
#include "vulkanbuffer.h"
#include "vulkancommands.h"
#include "vulkanswapchain.h"

#include "parallelfor.h"

#include <glm/gtc/packing.hpp>

#include "grid.h"
#include "scene.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>

namespace pose {

namespace {
// POSESTUDIO_NO_BLOOM=1: the bloom chain off — a diagnostic, for what of a bright image is the
// bloom's (a Gaussian splat capture's highlights, put back above 1.0 by the inverse tonemap,
// bloom as a lamp would).
const bool kNoBloom = std::getenv("POSESTUDIO_NO_BLOOM") != nullptr;
/// POSESTUDIO_SPLAT_SCALE=<0.25..1>: the DESKTOP photo layer's size as a share of the viewport
/// (hdrtarget.h) — the measuring lever for what the headset's splat scale buys; 1 as shipped.
const float kDesktopSplatScale = std::getenv("POSESTUDIO_SPLAT_SCALE") != nullptr
                                     ? static_cast<float>(std::atof(std::getenv("POSESTUDIO_SPLAT_SCALE")))
                                     : 1.0f;
/// POSESTUDIO_SPLAT_NO_EDGE=1: the composite's edge blend off (composite.frag, THE EDGE) — the
/// A/B: the scene's silhouette in front of a Gaussian splat scene as it was drawn until
/// 2026-11-12, blended with the backdrop and not with the capture behind it.
const bool kSplatEdgeBlend = std::getenv("POSESTUDIO_SPLAT_NO_EDGE") == nullptr;

/// THE CARTOON RENDERER'S GLOW: the luminance (of its display-referred colors) where the bloom
/// starts, and how much of the bloom target a Glow of 1 adds.
constexpr float kCartoonGlowThreshold = 0.45f;
constexpr float kCartoonGlowStrength = 0.9f;

/// The cartoon lines as the post chain draws them into a target @p heightPx pixels high: the
/// scene's settings, with what is sized in pixels of a 1080-pixel-high picture scaled to this one.
PostProcess::ToonLines toonLinesFor(const ToonSettings& toon, float heightPx, const Camera& camera) {
    const float            scale = toonPixelScale(heightPx);
    PostProcess::ToonLines lines;
    // (The camera's depth terms: the outlines are found in the scene's depth, sample by sample,
    // and a stored depth has to become the distance again — toonedge.frag's lineDepth.)
    lines.depthA = camera.projection()[2][2];
    lines.depthB = camera.projection()[3][2];
    lines.orthoScale = camera.orthographic() ? 1.0f / std::max(camera.distance(), 1.0e-3f) : 0.0f;
    const glm::vec3        ink = toonInk(toon); // (greyed with a Saturation under 1)
    lines.color[0] = ink.x;
    lines.color[1] = ink.y;
    lines.color[2] = ink.z;
    lines.tint = toon.lineTint;
    lines.outline = toon.outline;
    lines.crease = toon.crease;
    lines.texture = toon.textureLines;
    lines.widthPx = toon.lineWidth * scale;
    lines.tapPx = scale;
    lines.opacity = 1.0f;
    // The feature lines: their own width, and a pixel's size in the scene — the view's height
    // at a distance of one (a perspective view; the height itself in an orthographic one) over
    // the picture's.
    lines.feature = toon.featureLines;
    lines.featureWidthPx = toon.featureWidth * scale;
    lines.pixelWorld = 2.0f / (std::max(std::abs(camera.projection()[1][1]), 1.0e-6f) * std::max(heightPx, 1.0f));
    return lines;
}
} // namespace

namespace {

/// The cartoon renderer's line finder for this device: the variant that reads the scene's depth
/// sample by sample wherever the scene is multisampled (toonedge.frag has why).
const char* toonEdgeShader(const VulkanContext& context) {
    return context.sampleCount() > VK_SAMPLE_COUNT_1_BIT ? "toonedgems.frag" : "toonedge.frag";
}

UniqueSemaphore makeSemaphore(VkDevice device) {
    VkSemaphoreCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkSemaphore semaphore = VK_NULL_HANDLE;
    VK_CHECK(vkCreateSemaphore(device, &info, nullptr, &semaphore));
    return UniqueSemaphore(device, semaphore);
}

UniqueFence makeSignalledFence(VkDevice device) {
    VkFenceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    info.flags = VK_FENCE_CREATE_SIGNALED_BIT; // so the first wait doesn't block forever
    VkFence fence = VK_NULL_HANDLE;
    VK_CHECK(vkCreateFence(device, &info, nullptr, &fence));
    return UniqueFence(device, fence);
}

/// Sets the dynamic viewport + scissor to the whole of @p extent.
void setFullViewport(VkCommandBuffer cmd, VkExtent2D extent) {
    VkViewport viewport{};
    viewport.width = static_cast<float>(extent.width);
    viewport.height = static_cast<float>(extent.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    VkRect2D scissor{};
    scissor.extent = extent;
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
}

/// Begins @p hdr's offscreen HDR scene pass over @p extent, cleared, with the viewport set.
/// Five clear slots cover every attachment layout the HDR target uses (MSAA:
/// colorMS/depth/resolve/specMS/specResolve; single-sample: color/depth/spec). The color clears
/// to the viewport's background with alpha 0 — the HDR target's alpha is the SSS mask, and empty
/// pixels are not skin; the depth to the far plane; the SPECULAR attachments to zero (no specular
/// where nothing draws). The caller records the pass's content and ends it.
void beginScenePass(VkCommandBuffer cmd, const HdrTarget& hdr, VkExtent2D extent,
                    const glm::vec3& clearColor = glm::vec3(kViewportGreyLinear[0], kViewportGreyLinear[1],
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

/// Whether a swapchain format's STORE gamma-encodes (the engine writes linear values and relies
/// on it; a format that does not needs the composite to encode in the shader).
bool isSrgbFormat(VkFormat format) {
    return format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_R8G8B8A8_SRGB ||
           format == VK_FORMAT_A8B8G8R8_SRGB_PACK32;
}

// The outline's width is 2 logical pixels — Blender's default outline weight — scaled to
// physical pixels by the window's device pixel ratio (desktop) or the eye image's height (VR).
constexpr float kOutlineWidthLogicalPx = 2.0f;

} // namespace

/// VR Mode's targets (see beginVr): the eye-sized scene targets and post chain, the headset
/// composite's render pass (borrowed from the session), and the VR frame's own command buffer +
/// fence — one VR frame in flight, independent of the desktop frames' slots.
struct VulkanRenderer::VrTargets {
    VkRenderPass                 renderPass = VK_NULL_HANDLE; // the session's, over its images
    VkExtent2D                   extent{};
    bool                         encodeSrgb = false;
    bool                         reducedEffects = false; // no SSS / bloom in the eyes
    float                        outlineWidthPx = kOutlineWidthLogicalPx;
    bool                         hasFrame = false;     // a stereo frame has rendered: the eye targets hold one
    bool                         lastOutlined = false; // ... with an outline mask
    bool                         lastOutlineSplat = false; // ... of a splat scene (its mask is opacity)
    float                        lastPhotoUvScale[2] = {1.0f, 1.0f}; // ... with the photo layer at this UV scale (the mirror reads the frame's own, not the scale the next frame will draw at)
    std::unique_ptr<HdrTarget>   hdr;
    std::unique_ptr<OutlineMask> outline;
    std::unique_ptr<PostProcess> post;
    VkCommandBuffer              cmd = VK_NULL_HANDLE; // from the renderer's pool
    UniqueFence                  fence;
};

VulkanRenderer::VulkanRenderer(VulkanContext& context, VkExtent2D initialExtent,
                               std::string shaderDir)
    : m_context(context), m_timer(context, static_cast<uint32_t>(kMaxFramesInFlight) + 1),
      m_windowExtent(initialExtent) {
    // Every compiled shader is read up front: a missing .spv fails here with one clear message
    // (the usual cause is the shader-compile build step not having run) rather than partway
    // through pipeline construction. The blobs are kept: VR Mode builds a second post chain
    // from them later (beginVr).
    m_shaders = std::make_unique<ShaderLibrary>(std::move(shaderDir));
    ShaderLibrary& shaders = *m_shaders;
    shaders.preload();

    m_swapchain = std::make_unique<VulkanSwapchain>(m_context, m_windowExtent);

    // The scene renders offscreen into the HDR target (linear RGBA16F at the context's MSAA
    // count, resolved); scene pipelines are built against ITS render pass. The swapchain pass —
    // single-sample, no depth — then only ever runs the tonemapping composite.
    m_hdrTarget = std::make_unique<HdrTarget>(m_context, m_swapchain->extent(), shaders.get("fullscreen.vert"),
                                              shaders.get("photoresolve.frag"), kDesktopSplatScale);
    // The selection-outline mask is screen-sized too; the Scene's silhouette pipeline builds
    // against its pass, so it exists before the Scene.
    m_outlineMask = std::make_unique<OutlineMask>(m_context, m_swapchain->extent());

    m_scene = std::make_unique<Scene>(m_context, m_hdrTarget->renderPass(),
                                      m_outlineMask->renderPass(), m_hdrTarget->photoRenderPass(),
                                      shaders.get("mesh.vert"), shaders.get("mesh.frag"),
                                      shaders.get("skeleton.vert"), shaders.get("skeleton.frag"),
                                      shaders.get("shadow.vert"), shaders.get("shadow.frag"),
                                      shaders.get("background.vert"),
                                      shaders.get("background.frag"),
                                      shaders.get("outlinemask.frag"),
                                      shaders.get("splat.vert"), shaders.get("splat.frag"),
                                      shaders.get("splatmask.frag"));
    m_scene->buildSplatOccluderPipeline(m_hdrTarget->renderPass(), shaders.get("mesh.vert"), shaders.get("depthcutout.frag"));
    m_scene->buildCartoonCutoutPipeline(m_hdrTarget->renderPass(), shaders.get("mesh.vert"), shaders.get("meshcutout.frag"));

    // The grid samples the scene's shadow map (ground/contact shadow) through the scene-wide
    // set 3, so its pipeline is built against that layout — Scene must exist first.
    m_grid = std::make_unique<Grid>(m_context, m_hdrTarget->renderPass(),
                                    shaders.get("grid.vert"), shaders.get("grid.frag"),
                                    m_scene->iblSetLayout());

    // The Rendered mode's picture is drawn in the HDR scene pass (its pass object outlives resizes).
    m_traced = std::make_unique<TracedView>(m_context, m_hdrTarget->renderPass(), shaders.get("fullscreen.vert"),
                                            shaders.get("traced.frag"));

    m_postProcess = std::make_unique<PostProcess>(
        m_context, m_swapchain->renderPass(), m_hdrTarget->resolveInfo(),
        m_hdrTarget->specResolveInfo(), m_hdrTarget->photoInfo(), m_hdrTarget->coverageInfo(),
        m_hdrTarget->coverageFullInfo(), m_hdrTarget->depthInfo(), m_outlineMask->descriptorInfo(), m_swapchain->extent(),
        shaders.get("fullscreen.vert"), shaders.get("bloombright.frag"),
        shaders.get("bloomblur.frag"), shaders.get("composite.frag"),
        shaders.get("sssblur.frag"), shaders.get(toonEdgeShader(m_context)), shaders.get("toonline.frag"),
        shaders.get("toonfeature.frag"), shaders.get("toonthin.frag"));

    createCommandPool();
    createCommandBuffers();
    createSyncObjects();

    const VkExtent2D extent = m_swapchain->extent();
    m_camera.setViewportSize(static_cast<float>(extent.width), static_cast<float>(extent.height));
}

VulkanRenderer::~VulkanRenderer() {
    // Nothing in flight may reference these objects when we destroy them. The sync objects and
    // the command pool are RAII members, released after this body; the surface-dependent objects
    // are released here in dependency order (consumers before the targets/passes they sample or
    // were built against).
    vkDeviceWaitIdle(m_context.device());

    if (m_vr) {
        m_postProcess->clearMirrorSource(); // it points at the eye targets about to go
        m_vr.reset();
    }
    m_postProcess.reset();
    m_traced.reset();
    m_grid.reset();
    m_scene.reset();
    m_outlineMask.reset();
    m_hdrTarget.reset();
    m_swapchain.reset();
}

void VulkanRenderer::beginVr(VkRenderPass eyeRenderPass, VkExtent2D eyeExtent, bool encodeSrgb,
                             VkRenderPass eyeDepthRenderPass, bool reducedEffects, float splatScale) {
    endVr();
    // Nothing may be in flight: the VR frames write the per-frame UBO slots the desktop frames
    // were using, and from here on the desktop frame only composites (the mirror).
    vkDeviceWaitIdle(m_context.device());

    auto vr = std::make_unique<VrTargets>();
    vr->renderPass = eyeRenderPass;
    vr->extent = eyeExtent;
    vr->encodeSrgb = encodeSrgb;
    vr->reducedEffects = reducedEffects;
    // A headset image is ~2000 px tall; the 2-logical-pixel outline is scaled against a 1080p
    // frame so it stays a visible hairline in the headset and in the mirror.
    vr->outlineWidthPx = kOutlineWidthLogicalPx * std::max(1.0f, static_cast<float>(eyeExtent.height) / 1080.0f);
    // The same pass structure as the desktop targets (same formats, same MSAA count), so every
    // scene pipeline — built against the desktop targets' passes — is compatible with these. The
    // headset's depth layer is resolved per eye only when the session has a depth pass AND the
    // scene is multisampled: the resolve shader reads a multisampled image.
    const bool depthResolve = eyeDepthRenderPass != VK_NULL_HANDLE && m_context.sampleCount() != VK_SAMPLE_COUNT_1_BIT;
    ShaderLibrary& shaders = *m_shaders;
    vr->hdr = std::make_unique<HdrTarget>(m_context, eyeExtent, shaders.get("fullscreen.vert"),
                                          shaders.get("photoresolve.frag"), splatScale);
    vr->outline = std::make_unique<OutlineMask>(m_context, eyeExtent);
    vr->post = std::make_unique<PostProcess>(
        m_context, eyeRenderPass, vr->hdr->resolveInfo(), vr->hdr->specResolveInfo(),
        vr->hdr->photoInfo(), vr->hdr->coverageInfo(), vr->hdr->coverageFullInfo(), vr->hdr->depthInfo(),
        vr->outline->descriptorInfo(), eyeExtent, shaders.get("fullscreen.vert"),
        shaders.get("bloombright.frag"), shaders.get("bloomblur.frag"), shaders.get("composite.frag"),
        shaders.get("sssblur.frag"), shaders.get(toonEdgeShader(m_context)), shaders.get("toonline.frag"),
        shaders.get("toonfeature.frag"), shaders.get("toonthin.frag"));
    vr->post->setOutlineStyle(m_selectionStyle.outlineColor, m_selectionStyle.outlineOpacity);
    if (depthResolve) {
        vr->post->enableDepthResolve(eyeDepthRenderPass, vr->hdr->depthInfo(),
                                     static_cast<uint32_t>(m_context.sampleCount()), shaders.get("fullscreen.vert"),
                                     shaders.get("depthresolve.frag"));
    }

    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = m_commandPool.get();
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VK_CHECK(vkAllocateCommandBuffers(m_context.device(), &ai, &vr->cmd));
    vr->fence = makeSignalledFence(m_context.device());

    // The desktop composite mirrors the eye targets from now on.
    m_postProcess->setMirrorSource(vr->hdr->resolveInfo(), vr->post->bloomInfo(), vr->outline->descriptorInfo(),
                                   vr->hdr->photoInfo(), vr->hdr->coverageInfo(), vr->hdr->coverageFullInfo());
    m_vr = std::move(vr);
}

void VulkanRenderer::setVrSplatScale(float scale) {
    if (m_vr) {
        m_vr->hdr->setPhotoScale(scale);
    }
}

void VulkanRenderer::endVr() {
    if (!m_vr) {
        return;
    }
    vkDeviceWaitIdle(m_context.device());
    m_postProcess->clearMirrorSource();
    if (m_vr->cmd != VK_NULL_HANDLE) {
        vkFreeCommandBuffers(m_context.device(), m_commandPool.get(), 1, &m_vr->cmd);
    }
    m_vr.reset();
}

void VulkanRenderer::drawVrFrame(const VrEyeView views[2], const VkFramebuffer eyeFramebuffers[2],
                                 const VkFramebuffer eyeDepthFramebuffers[2]) {
    if (!m_vr) {
        return;
    }
    static_assert(kMaxFramesInFlight >= 2, "each eye writes its own per-frame UBO slot");
    VkDevice device = m_context.device();
    const VkFence fence = m_vr->fence.get();
    // One VR frame in flight: the previous frame's command buffer and the UBO slots both eyes
    // write must be free before this one records — and so must the desktop frames' (a desktop
    // frame recorded before the first stereo frame still renders the scene through those slots;
    // afterwards it only composites the mirror and these waits are free).
    VK_CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
    for (const UniqueFence& desktopFence : m_inFlightFences) {
        const VkFence handle = desktopFence.get();
        VK_CHECK(vkWaitForFences(device, 1, &handle, VK_TRUE, UINT64_MAX));
    }
    m_timer.read(kVrTimingSlot, m_vrGpuTimings); // the previous VR frame's GPU time, now complete

    VkCommandBuffer cmd = m_vr->cmd;
    VK_CHECK(vkResetCommandBuffer(cmd, 0));
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    VK_CHECK(vkBeginCommandBuffer(cmd, &begin));
    m_timer.begin(cmd, kVrTimingSlot);

    // The shadow map is view-independent: once per frame, shared by both eyes.
    m_scene->recordShadowPass(cmd, 0);

    const bool pbr = m_scene->isPbr();
    const bool post = !m_vr->reducedEffects; // the SSS blur + bloom (skipped on a lighter GPU)
    const bool tonemap = pbr && m_scene->lightingSettings().tonemap;
    bool outlined = false;
    // Right eye first, LEFT eye last: the eye targets are reused by both eyes in sequence, so
    // they end the frame holding the left eye — the one the desktop mirror composites.
    for (int eye = 1; eye >= 0; --eye) {
        Camera eyeCamera;
        // The eye's viewport size FIRST — the splats' focal lengths are read off the projection
        // AND the viewport; a default Camera's is 1x1 px, through which every splat's quad came
        // out several screens wide and a capture of half a million splats hung the GPU — and
        // THEN the tracked view: setViewportSize rebuilds an orbit camera's projection, and set
        // after the explicit view it replaced each eye's off-centre frustum with the desktop's
        // symmetric 50° one (every eye magnified twice over: the stereo broken). The Camera
        // keeps an explicit projection through it now as well; the order is belt and braces.
        eyeCamera.setViewportSize(static_cast<float>(m_vr->extent.width), static_cast<float>(m_vr->extent.height));
        eyeCamera.setExplicitView(views[eye].view, views[eye].projection);
        // The splats' far-first sort goes to its worker thread here: a headset frame cannot wait
        // on it (sorted on this thread per head turn it was 10 ms of every 14 ms frame).
        outlined = recordScenePasses(cmd, eyeCamera, static_cast<uint32_t>(eye), *m_vr->hdr, *m_vr->outline,
                                     *m_vr->post, m_vr->extent, post, /*asyncSplatSort=*/true);

        VkRenderPassBeginInfo eyePass{};
        eyePass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        eyePass.renderPass = m_vr->renderPass;
        eyePass.framebuffer = eyeFramebuffers[eye];
        eyePass.renderArea.extent = m_vr->extent;
        vkCmdBeginRenderPass(cmd, &eyePass, VK_SUBPASS_CONTENTS_INLINE);
        setFullViewport(cmd, m_vr->extent);
        PostProcess::CompositeOptions options;
        options.encodeSrgb = m_vr->encodeSrgb;
        m_vr->hdr->photoUvScale(options.photoUvScale);
        options.outlineFromSplats = m_scene->selectedIsSplat();
        options.edgeMode = kSplatEdgeBlend ? m_vr->hdr->coverageMode() : 0;
        // Bloom is added only where recordScenePasses rendered it (PBR or a cartoon Glow, full
        // effects, no lever).
        const bool eyeBloom = sceneBloom(post, options.bloomStrength);
        m_vr->post->recordComposite(cmd, tonemap, eyeBloom, outlined ? m_vr->outlineWidthPx : 0.0f, options);
        vkCmdEndRenderPass(cmd);

        // The eye's depth, for the runtime's reprojection (XR_KHR_composition_layer_depth).
        if (eyeDepthFramebuffers != nullptr && eyeDepthFramebuffers[eye] != VK_NULL_HANDLE &&
            m_vr->post->hasDepthResolve()) {
            m_vr->post->recordDepthResolve(cmd, eyeDepthFramebuffers[eye], m_vr->extent);
        }
    }
    m_vr->lastOutlined = outlined;
    m_vr->lastOutlineSplat = m_scene->selectedIsSplat();
    m_vr->hdr->photoUvScale(m_vr->lastPhotoUvScale);
    m_vr->hasFrame = true;
    m_timer.end(cmd);
    VK_CHECK(vkEndCommandBuffer(cmd));

    VK_CHECK(vkResetFences(device, 1, &fence));
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    VK_CHECK(vkQueueSubmit(m_context.graphicsQueue(), 1, &submit, fence));
}

void VulkanRenderer::notifyResize(VkExtent2D newExtent) {
    // Expose events report the current size too — only a real change needs a swapchain rebuild,
    // otherwise every un-obscure of the window would trigger a device-idle + full rebuild.
    if (newExtent.width == m_windowExtent.width && newExtent.height == m_windowExtent.height) {
        return;
    }
    m_windowExtent = newExtent;
    m_framebufferResized = true;
}

bool VulkanRenderer::addModel(const ModelData& data) {
    return m_scene->addModel(data);
}

void VulkanRenderer::addSplatModel(const SplatData& data, const glm::mat4& transform) {
    m_scene->addSplatModel(data, transform);
}

void VulkanRenderer::deleteModel(std::size_t index) {
    // The model's buffers and descriptor sets may be referenced by command buffers still in
    // flight; wait for the device to finish before the scene frees them.
    vkDeviceWaitIdle(m_context.device());
    m_scene->removeModel(index);
}

void VulkanRenderer::clearModels() {
    vkDeviceWaitIdle(m_context.device()); // same in-flight-frame guard as deleteModel
    m_scene->clearModels();
}

bool VulkanRenderer::frameSelected() {
    glm::vec3 mn;
    glm::vec3 mx;
    if (!m_scene || !m_scene->framingBounds(mn, mx)) {
        return false;
    }
    // The box's bounding sphere: fits from every orbit angle, so the frame never clips a corner
    // as the user orbits on from it.
    const glm::vec3 center = 0.5f * (mn + mx);
    const float radius = std::max(0.5f * glm::length(mx - mn), 0.05f);
    m_camera.frame(center, radius);
    return true;
}

void VulkanRenderer::applyBakedEnvironment(const BakedEnvironment& baked) {
    if (m_scene) {
        m_scene->applyBakedEnvironment(baked);
    }
}

void VulkanRenderer::createCommandPool() {
    VkCommandPoolCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; // we reset+rerecord each frame
    ci.queueFamilyIndex = m_context.graphicsFamily();
    VkCommandPool pool = VK_NULL_HANDLE;
    VK_CHECK(vkCreateCommandPool(m_context.device(), &ci, nullptr, &pool));
    m_commandPool.reset(m_context.device(), pool);
}

void VulkanRenderer::createCommandBuffers() {
    m_commandBuffers.resize(kMaxFramesInFlight);
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = m_commandPool.get();
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = static_cast<uint32_t>(m_commandBuffers.size());
    VK_CHECK(vkAllocateCommandBuffers(m_context.device(), &ai, m_commandBuffers.data()));
}

void VulkanRenderer::createSyncObjects() {
    VkDevice device = m_context.device();
    m_imageAvailableSemaphores.clear();
    m_inFlightFences.clear();
    m_renderFinishedSemaphores.clear();
    for (int i = 0; i < kMaxFramesInFlight; ++i) {
        m_imageAvailableSemaphores.push_back(makeSemaphore(device));
        m_inFlightFences.push_back(makeSignalledFence(device));
    }
    for (uint32_t i = 0; i < m_swapchain->imageCount(); ++i) {
        m_renderFinishedSemaphores.push_back(makeSemaphore(device));
    }
}

void VulkanRenderer::recreateSwapchain() {
    // Skip while minimised — a zero-sized swapchain is invalid; we'll rebuild once the
    // window has real extent again.
    if (m_windowExtent.width == 0 || m_windowExtent.height == 0) {
        return;
    }
    // The cached Qt extent can lag the surface: if the window was minimised between an update
    // request and this rebuild (acquire/present returned OUT_OF_DATE while m_windowExtent is
    // still the pre-minimise size), the SURFACE reports 0x0 — and creating a swapchain with a
    // zero imageExtent is a spec violation. Check the authoritative source before rebuilding.
    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_context.physicalDevice(), m_context.surface(),
                                                  &caps) == VK_SUCCESS &&
        caps.currentExtent.width != std::numeric_limits<uint32_t>::max() &&
        (caps.currentExtent.width == 0 || caps.currentExtent.height == 0)) {
        return; // surface currently has no area; the next real resize/expose rebuilds
    }
    vkDeviceWaitIdle(m_context.device());

    const uint32_t oldImageCount = m_swapchain->imageCount();
    m_swapchain->recreate(m_windowExtent);

    // The per-image renderFinished semaphores must match the (possibly new) image count.
    if (m_swapchain->imageCount() != oldImageCount) {
        m_renderFinishedSemaphores.clear();
        for (uint32_t i = 0; i < m_swapchain->imageCount(); ++i) {
            m_renderFinishedSemaphores.push_back(makeSemaphore(m_context.device()));
        }
    }

    const VkExtent2D extent = m_swapchain->extent();
    // The offscreen HDR target, the outline mask, and the bloom targets track the swapchain size
    // (the device is idle here).
    m_hdrTarget->resize(extent);
    m_outlineMask->resize(extent);
    m_postProcess->resize(extent, m_hdrTarget->resolveInfo(), m_hdrTarget->specResolveInfo(), m_hdrTarget->photoInfo(),
                          m_hdrTarget->coverageInfo(), m_hdrTarget->coverageFullInfo(), m_hdrTarget->depthInfo(),
                          m_outlineMask->descriptorInfo());
    m_camera.setViewportSize(static_cast<float>(extent.width), static_cast<float>(extent.height));
    m_framebufferResized = false;
}

bool VulkanRenderer::drawFrame() {
    if (m_windowExtent.width == 0 || m_windowExtent.height == 0) {
        return false; // minimised: nothing to draw (the next expose/resize re-arms drawing)
    }

    VkDevice device = m_context.device();
    const VkFence inFlight = m_inFlightFences[m_currentFrame].get();
    const VkSemaphore imageAvailable = m_imageAvailableSemaphores[m_currentFrame].get();
    VK_CHECK(vkWaitForFences(device, 1, &inFlight, VK_TRUE, UINT64_MAX));
    m_timer.read(m_currentFrame, m_gpuTimings); // the frame this slot last rendered, now complete

    uint32_t imageIndex = 0;
    VkResult acquire = vkAcquireNextImageKHR(device, m_swapchain->handle(), UINT64_MAX,
                                             imageAvailable, VK_NULL_HANDLE, &imageIndex);
    if (acquire == VK_ERROR_OUT_OF_DATE_KHR) {
        recreateSwapchain();
        return true; // this frame was skipped; the caller must schedule one at the new size
    }
    if (acquire != VK_SUCCESS && acquire != VK_SUBOPTIMAL_KHR) {
        VK_CHECK(acquire);
    }

    // FRAME CAPTURE (requestCapture): this frame's composited image is copied into a host buffer.
    const VkExtent2D captureExtent = m_swapchain->extent();
    const bool capturing = m_captureRequested && m_swapchain->readable();
    VulkanBuffer captureBuffer;
    if (capturing) {
        captureBuffer = VulkanBuffer(m_context, static_cast<VkDeviceSize>(captureExtent.width) * captureExtent.height * 4,
                                     VK_BUFFER_USAGE_TRANSFER_DST_BIT, VMA_MEMORY_USAGE_AUTO,
                                     VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    }

    VkCommandBuffer cmd = m_commandBuffers[m_currentFrame];
    VK_CHECK(vkResetCommandBuffer(cmd, 0));
    recordCommandBuffer(cmd, imageIndex, capturing ? captureBuffer.handle() : VK_NULL_HANDLE);

    // Reset the fence only once we're committing to a submit that will re-signal it: an early-out
    // above — or a throw during recording — must leave it signalled, because an unsignalled fence
    // with no pending submit deadlocks the next frame's infinite vkWaitForFences.
    VK_CHECK(vkResetFences(device, 1, &inFlight));

    const VkSemaphore renderFinished = m_renderFinishedSemaphores[imageIndex].get();
    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &imageAvailable;
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &renderFinished;
    VK_CHECK(vkQueueSubmit(m_context.graphicsQueue(), 1, &submit, inFlight));
    if (capturing) {
        // (A diagnostic path: waiting for the frame here is its whole cost.)
        m_captureRequested = false;
        VK_CHECK(vkWaitForFences(device, 1, &inFlight, VK_TRUE, UINT64_MAX));
        // (No invalidate before the read: every host-access buffer is HOST_COHERENT by
        // construction — vulkanbuffer.cpp.)
        const VkFormat format = m_swapchain->colorFormat();
        m_capture.width = captureExtent.width;
        m_capture.height = captureExtent.height;
        m_capture.bgra = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_B8G8R8A8_UNORM;
        const auto* bytes = static_cast<const unsigned char*>(captureBuffer.mappedData());
        const std::size_t count = static_cast<std::size_t>(captureExtent.width) * captureExtent.height * 4;
        if (bytes != nullptr) {
            m_capture.pixels.assign(bytes, bytes + count);
        } else {
            m_capture.pixels.clear();
        }
    }

    VkSwapchainKHR swapchain = m_swapchain->handle();
    VkPresentInfoKHR present{};
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &renderFinished;
    present.swapchainCount = 1;
    present.pSwapchains = &swapchain;
    present.pImageIndices = &imageIndex;

    bool needsRedraw = false;
    VkResult presentResult = vkQueuePresentKHR(m_context.presentQueue(), &present);
    if (presentResult == VK_ERROR_OUT_OF_DATE_KHR || presentResult == VK_SUBOPTIMAL_KHR ||
        m_framebufferResized) {
        recreateSwapchain();
        needsRedraw = true; // the presented frame predates the rebuild — draw once at the new size
    } else if (presentResult != VK_SUCCESS) {
        VK_CHECK(presentResult);
    }

    m_currentFrame = (m_currentFrame + 1) % kMaxFramesInFlight;
    return needsRedraw;
}

bool VulkanRenderer::takeCapture(CapturedFrame& out) {
    if (m_capture.pixels.empty()) {
        return false;
    }
    out = std::move(m_capture);
    m_capture = CapturedFrame{};
    return true;
}

bool VulkanRenderer::renderSplatLayers(uint32_t width, uint32_t height, bool cutAtFloor, float floorHeight,
                                       SplatLayers& out) {
    if (!m_scene->hasSplats() || width == 0 || height == 0) {
        return false;
    }
    // No frame is in flight while this runs: frame slot 0's camera block, pose buffers and splat
    // order are this picture's for its length, and the next frame writes its own again.
    vkDeviceWaitIdle(m_context.device());
    const uint32_t   slot = 0;
    const VkExtent2D extent{width, height};

    // Scene targets of the picture's own size, for these two draws alone: the same passes the
    // viewport's splats are drawn by (every scene pipeline is render-pass-compatible with them,
    // as with VR Mode's), freed when the layers have been read.
    ShaderLibrary& shaders = *m_shaders;
    HdrTarget      target(m_context, extent, shaders.get("fullscreen.vert"), shaders.get("photoresolve.frag"), 1.0f);

    // The viewport's view through the picture's shape (the camera's height is the render's).
    Camera camera = m_camera;
    camera.setViewportSize(static_cast<float>(width), static_cast<float>(height));
    m_scene->writeCameraUbo(camera, slot);
    const glm::vec4 cut = cutAtFloor ? glm::vec4(floorHeight, camera.position().y >= floorHeight ? 1.0f : -1.0f, 0.0f, 0.0f)
                                     : glm::vec4(0.0f);

    const VkDeviceSize bytes = static_cast<VkDeviceSize>(width) * height * 4u * sizeof(uint16_t);
    const auto         readback = [&]() {
        return VulkanBuffer(m_context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VMA_MEMORY_USAGE_AUTO,
                            VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    };
    VulkanBuffer allBuffer = readback();
    VulkanBuffer frontBuffer = readback();

    submitImmediate(m_context, [&](VkCommandBuffer cmd) {
        // The scene pass, for its DEPTH alone (its color is never read here): cleared — nothing
        // stands in front of the plate — or filled with the scene's surfaces as occluders of
        // the front layer.
        const auto scenePass = [&](bool occluders) {
            beginScenePass(cmd, target, extent);
            if (occluders) {
                m_scene->recordSplatOccluders(cmd, slot, /*opaque=*/true, /*fine=*/true);
            }
            vkCmdEndRenderPass(cmd);
        };
        const auto copyLayer = [&](VkBuffer into) {
            const VkImageSubresourceRange range = wholeImageRange(VK_IMAGE_ASPECT_COLOR_BIT);
            transitionImage(cmd, target.photoImage(), range, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {width, height, 1};
            vkCmdCopyImageToBuffer(cmd, target.photoImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, into, 1, &region);
            transitionImage(cmd, target.photoImage(), range, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        };

        scenePass(false);
        target.recordPhotoPass(cmd, [&] { m_scene->recordSplats(cmd, camera, slot, /*asyncSort=*/false); });
        copyLayer(allBuffer.handle());

        scenePass(true);
        target.recordPhotoPass(cmd, [&] { m_scene->recordSplats(cmd, camera, slot, /*asyncSort=*/false, cut); });
        copyLayer(frontBuffer.handle());
    });

    // Half floats to floats, the rows across the cores.
    out.width = width;
    out.height = height;
    const std::size_t values = static_cast<std::size_t>(width) * height * 4u;
    out.all.resize(values);
    out.front.resize(values);
    const auto unpack = [&](const VulkanBuffer& from, std::vector<float>& into) {
        const auto* halves = static_cast<const uint16_t*>(from.mappedData());
        parallelFor(static_cast<int>(height), [&](int y) {
            const std::size_t row = static_cast<std::size_t>(y) * width * 4u;
            for (std::size_t i = row; i < row + static_cast<std::size_t>(width) * 4u; ++i) {
                into[i] = glm::unpackHalf1x16(halves[i]);
            }
        });
    };
    unpack(allBuffer, out.all);
    unpack(frontBuffer, out.front);
    return true;
}

bool VulkanRenderer::renderCartoon(uint32_t width, uint32_t height, int supersample, bool transparent, CartoonImage& out) {
    if (width == 0 || height == 0) {
        return false;
    }
    // No frame is in flight while this runs: frame slot 0's camera block and pose buffers are this
    // picture's for its length, and the next frame writes its own again.
    vkDeviceWaitIdle(m_context.device());

    // The scene as a PICTURE in the cartoon mode, whatever the viewport shows — put back when the
    // picture is made (or could not be).
    struct PictureState {
        Scene& scene;
        int    mode;
        ~PictureState() {
            scene.setCleanFrame(false);
            scene.setShadeMode(mode);
        }
    } restore{*m_scene, m_scene->shadeMode()};
    m_scene->setShadeMode(cartoonShadeMode());
    m_scene->setCleanFrame(true);

    // The supersampling the device can hold: never over its largest image, nor over 40 million
    // samples a picture (a 4K picture at 2x is 33) — and one lower again wherever the targets
    // themselves cannot be had.
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(m_context.physicalDevice(), &properties);
    const uint32_t largest = properties.limits.maxImageDimension2D;
    if (width > largest || height > largest) {
        throw VulkanError("The picture is larger than this graphics device can draw.");
    }
    int factor = std::clamp(supersample, 1, 4);
    while (factor > 1 && (width * static_cast<uint32_t>(factor) > largest || height * static_cast<uint32_t>(factor) > largest ||
                          static_cast<double>(width) * height * factor * factor > 40.0e6)) {
        --factor;
    }
    for (;; --factor) {
        try {
            renderCartoonAt(width, height, factor, transparent, out);
            return true;
        } catch (const VulkanError&) {
            if (factor <= 1) {
                throw;
            }
            vkDeviceWaitIdle(m_context.device()); // (nothing of the failed attempt is left in flight)
        }
    }
}

void VulkanRenderer::renderCartoonAt(uint32_t width, uint32_t height, int supersample, bool transparent,
                                     CartoonImage& out) {
    const uint32_t   slot = 0;
    const uint32_t   factor = static_cast<uint32_t>(supersample);
    const VkExtent2D extent{width * factor, height * factor};
    const VkDevice   device = m_context.device();
    ShaderLibrary&   shaders = *m_shaders;

    // The picture's own targets, for this render alone: the scene targets every scene pipeline is
    // render-pass-compatible with (as VR Mode's and the splat layers' are), a post chain over
    // them, and — where the viewport composites into its swapchain — one linear RGBA16F image
    // the composite draws into and a copy reads back.
    HdrTarget target(m_context, extent, shaders.get("fullscreen.vert"), shaders.get("photoresolve.frag"), 1.0f);
    std::array<VkSubpassDependency, 2> deps{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL; // an earlier copy out of the image, before it is drawn again
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    deps[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].srcSubpass = 0; // … and the drawing, before the copy reads it
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    deps[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    const UniqueRenderPass picturePass = RenderPassBuilder()
                                             .color(HdrTarget::kColorFormat, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                                    VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL)
                                             .dependencies(deps)
                                             .build(device);
    AttachmentImage picture(m_context, HdrTarget::kColorFormat, extent, VK_SAMPLE_COUNT_1_BIT,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageView       pictureView = picture.view();
    const UniqueFramebuffer pictureFb = createFramebuffer(device, picturePass.get(), &pictureView, 1, extent);
    // (The outline mask is the viewport's: a valid image the composite never reads here — a
    // picture has no selection outline.)
    PostProcess post(m_context, picturePass.get(), target.resolveInfo(), target.specResolveInfo(), target.photoInfo(),
                     target.coverageInfo(), target.coverageFullInfo(), target.depthInfo(), m_outlineMask->descriptorInfo(),
                     extent, shaders.get("fullscreen.vert"), shaders.get("bloombright.frag"), shaders.get("bloomblur.frag"),
                     shaders.get("composite.frag"), shaders.get("sssblur.frag"), shaders.get(toonEdgeShader(m_context)),
                     shaders.get("toonline.frag"), shaders.get("toonfeature.frag"), shaders.get("toonthin.frag"));

    // The viewport's view through the picture's shape (the camera's height is the render's).
    Camera camera = m_camera;
    camera.setViewportSize(static_cast<float>(extent.width), static_cast<float>(extent.height));

    const VkDeviceSize bytes = static_cast<VkDeviceSize>(extent.width) * extent.height * 4u * sizeof(uint16_t);
    const auto         readback = [&]() {
        return VulkanBuffer(m_context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VMA_MEMORY_USAGE_AUTO,
                            VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    };
    // A TRANSPARENT picture is the scene drawn twice, over black and over white: what the two
    // differ by is what of the backdrop shows through — exactly, for every kind of drawing there
    // is (an antialiased edge, a line, the floor's shadow, glass, a blended lash).
    VulkanBuffer first = readback();
    VulkanBuffer second;
    if (transparent) {
        second = readback();
    }

    submitImmediate(m_context, [&](VkCommandBuffer cmd) {
        m_scene->recordShadowPass(cmd, slot);
        const auto draw = [&](const glm::vec3* backdrop, VkBuffer into) {
            recordScenePasses(cmd, camera, slot, target, *m_outlineMask, post, extent, /*postEffects=*/true,
                              /*asyncSplatSort=*/false, /*picture=*/true, backdrop);
            VkRenderPassBeginInfo pass{};
            pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            pass.renderPass = picturePass.get();
            pass.framebuffer = pictureFb.get();
            pass.renderArea.extent = extent;
            vkCmdBeginRenderPass(cmd, &pass, VK_SUBPASS_CONTENTS_INLINE);
            setFullViewport(cmd, extent);
            PostProcess::CompositeOptions options; // (no sRGB encode: the picture is read back linear)
            target.photoUvScale(options.photoUvScale);
            options.edgeMode = kSplatEdgeBlend ? target.coverageMode() : 0;
            const bool bloom = sceneBloom(true, options.bloomStrength);
            post.recordComposite(cmd, /*tonemap=*/false, bloom, /*outlineWidthPx=*/0.0f, options);
            vkCmdEndRenderPass(cmd);
            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {extent.width, extent.height, 1};
            vkCmdCopyImageToBuffer(cmd, picture.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, into, 1, &region);
        };
        if (transparent) {
            const glm::vec3 black(0.0f);
            const glm::vec3 white(1.0f);
            draw(&black, first.handle());
            draw(&white, second.handle());
        } else {
            draw(nullptr, first.handle());
        }
    });

    // Half floats to floats, averaged down over each pixel's block of samples in linear light —
    // the rows across the cores.
    out.width = width;
    out.height = height;
    out.supersample = supersample;
    out.rgba.assign(static_cast<std::size_t>(width) * height * 4u, 0.0f);
    const auto* overBlack = static_cast<const uint16_t*>(first.mappedData());
    const auto* overWhite = transparent ? static_cast<const uint16_t*>(second.mappedData()) : nullptr;
    if (overBlack == nullptr || (transparent && overWhite == nullptr)) {
        throw VulkanError("The picture could not be read back from the graphics device.");
    }
    const float       share = 1.0f / static_cast<float>(factor * factor);
    const std::size_t stride = static_cast<std::size_t>(extent.width) * 4u;
    parallelFor(static_cast<int>(height), [&](int y) {
        float* row = out.rgba.data() + static_cast<std::size_t>(y) * width * 4u;
        for (uint32_t x = 0; x < width; ++x) {
            float sum[3] = {0.0f, 0.0f, 0.0f};
            float through = 0.0f; // how much of the backdrop shows (a transparent picture)
            for (uint32_t sy = 0; sy < factor; ++sy) {
                const std::size_t at = (static_cast<std::size_t>(y) * factor + sy) * stride +
                                       static_cast<std::size_t>(x) * factor * 4u;
                for (uint32_t sx = 0; sx < factor; ++sx) {
                    const uint16_t* p = overBlack + at + static_cast<std::size_t>(sx) * 4u;
                    const float     r = glm::unpackHalf1x16(p[0]);
                    const float     g = glm::unpackHalf1x16(p[1]);
                    const float     b = glm::unpackHalf1x16(p[2]);
                    sum[0] += r;
                    sum[1] += g;
                    sum[2] += b;
                    if (overWhite != nullptr) {
                        const uint16_t* q = overWhite + at + static_cast<std::size_t>(sx) * 4u;
                        through += (glm::unpackHalf1x16(q[0]) - r + glm::unpackHalf1x16(q[1]) - g + glm::unpackHalf1x16(q[2]) - b) /
                                   3.0f;
                    }
                }
            }
            row[x * 4u + 0] = sum[0] * share;
            row[x * 4u + 1] = sum[1] * share;
            row[x * 4u + 2] = sum[2] * share;
            row[x * 4u + 3] = overWhite != nullptr ? std::clamp(1.0f - through * share, 0.0f, 1.0f) : 1.0f;
        }
    });
}

void VulkanRenderer::setSelectionStyle(const SelectionStyle& style) {
    m_selectionStyle = style;
    if (m_postProcess) {
        m_postProcess->setOutlineStyle(style.outlineColor, style.outlineOpacity);
    }
    if (m_vr && m_vr->post) {
        m_vr->post->setOutlineStyle(style.outlineColor, style.outlineOpacity);
    }
    if (m_scene) {
        m_scene->setSelectionStyle(style);
    }
}

bool VulkanRenderer::sceneBloom(bool postEffects, float& strength) const {
    if (kNoBloom || !postEffects) {
        return false;
    }
    if (m_scene->isPbr()) {
        return true; // (the composite's own strength)
    }
    if (m_scene->isCartoon() && m_scene->toonSettings().glow > 0.0f) {
        strength = m_scene->toonSettings().glow * kCartoonGlowStrength;
        return true;
    }
    return false;
}

bool VulkanRenderer::recordScenePasses(VkCommandBuffer cmd, const Camera& camera, uint32_t frameSlot,
                                       HdrTarget& hdr, OutlineMask& outline, PostProcess& post,
                                       VkExtent2D extent, bool postEffects, bool asyncSplatSort, bool picture,
                                       const glm::vec3* clearOverride) {
    // Selection-outline mask (its own small pass, skipped when nothing is selected — or when the
    // outline's opacity is 0: Preferences → Selection): the composite dilates it into the outline,
    // so it too must precede the composite's pass. (A picture has no selection marks.)
    const bool outlined = !picture && m_selectionStyle.outlineOpacity > 0.0f &&
                          m_scene->recordOutlinePass(cmd, camera, frameSlot, outline, asyncSplatSort);

    // --- Offscreen HDR scene pass: backdrop + meshes + grid, in LINEAR HDR. --------------------
    // The clear color is the viewport's grey — or, in the cartoon mode with a paper background,
    // the paper (toonsettings.h) — unless the caller names one.
    const bool          cartoon = m_scene->isCartoon();
    const ToonSettings& toon = m_scene->toonSettings();
    glm::vec3           clearColor(kViewportGreyLinear[0], kViewportGreyLinear[1], kViewportGreyLinear[2]);
    if (cartoon && toon.paperBackground) {
        clearColor = toonPaper(toon);
    }
    if (clearOverride != nullptr) {
        clearColor = *clearOverride;
    }
    beginScenePass(cmd, hdr, extent, clearColor);

    // Imported meshes first (opaque, depth test+write), then the grid — a transparent overlay
    // that depth-tests against scene geometry and blends; the scene's set 3 + light matrix +
    // shadow dials feed its PCSS ground shadow.
    m_scene->record(cmd, camera, frameSlot);
    const LightingSettings& lighting = m_scene->lightingSettings();
    // (A picture's floor is its shadow alone: the grid's lines are the viewport's.)
    m_grid->record(cmd, camera, m_scene->iblSet(), m_scene->lightViewProj(),
                   glm::vec4(lighting.shadowIntensity, lighting.shadowSoftness,
                             lighting.shadowReach, picture ? 1.0f : 0.0f));
    // With a Gaussian splat scene in the picture, the SEE-THROUGH meshes — hair cards, lashes, a
    // pane — write the depth they have, last of all (nothing drawn above is changed by it): the
    // splats are tested against the scene's depth, and a capture behind a head of hair cards was
    // otherwise drawn over the hair (depthcutout.frag).
    if (m_scene->hasSplats()) {
        m_scene->recordSplatOccluders(cmd, frameSlot, /*opaque=*/false, /*fine=*/false);
    }
    vkCmdEndRenderPass(cmd);

    // --- The PHOTO pass: the Gaussian splats, over the resolved scene depth. --------------------
    recordPhotoLayer(cmd, camera, frameSlot, hdr, asyncSplatSort, /*timed=*/!picture);

    // --- THE CARTOON RENDERER: its lines, found in what the scene pass recorded and blended into
    // the scene's color (postprocess.h: recordToonLines), then its Glow — the bloom chain over
    // the display-referred picture, from a lower threshold. ----------------------------------
    if (cartoon) {
        if (toon.lines && m_scene->hasMeshes()) {
            post.recordToonLines(cmd, toonLinesFor(toon, static_cast<float>(extent.height), camera));
        }
        float glow = 0.0f;
        if (sceneBloom(postEffects, glow)) {
            post.recordBloom(cmd, kCartoonGlowThreshold);
        }
    }

    // --- SSSSS then bloom (PBR mode only — the stylized modes author display-ready values;
    // VR Mode's reduced-effects preference skips both). -------------------------------------
    if (m_scene->isPbr() && postEffects) {
        // The SSS blur diffuses the skin the opaque pass drew and adds its specular back: with no
        // mesh in the scene (a capture alone) there is neither, and its two full-res passes an
        // eye are a third of a headset frame the splats could have (their scale follows).
        if (m_scene->hasMeshes()) {
            post.recordSss(cmd); // diffuses skin in place (HDR alpha = the SSS mask)
        }
        if (!kNoBloom) {
            post.recordBloom(cmd); // then blooms the diffused image
        }
    }
    return outlined;
}

void VulkanRenderer::recordPhotoLayer(VkCommandBuffer cmd, const Camera& camera, uint32_t frameSlot,
                                      HdrTarget& hdr, bool asyncSplatSort, bool timed) {
    // The splats are drawn single-sample over the resolved scene depth (hdrtarget.h) — far-first,
    // alpha-blended, depth-tested against the meshes and the grid's floor line alike; the
    // composite lays the layer over the tonemapped scene. Their pixel footprints are sized
    // against the LAYER's viewport, which may be smaller than the scene's: a camera of the same
    // view through that size (an explicit view keeps its projection through setViewportSize).
    if (timed) {
        m_timer.beginSplats(cmd); // the splat pass's GPU time, for the perf readouts
    }
    if (m_scene->hasSplats()) {
        Camera photoCamera;
        photoCamera.setExplicitView(camera.view(), camera.projection());
        const VkExtent2D photoExtent = hdr.photoExtent();
        photoCamera.setViewportSize(static_cast<float>(photoExtent.width), static_cast<float>(photoExtent.height));
        hdr.recordPhotoPass(cmd, [&] { m_scene->recordSplats(cmd, photoCamera, frameSlot, asyncSplatSort); });
    } else {
        // (Run empty: cleared, so nothing of an earlier frame's is laid over the picture.)
        hdr.recordPhotoPass(cmd, {});
    }
    if (timed) {
        m_timer.endSplats(cmd);
    }
}

float* VulkanRenderer::beginTracedImage(uint32_t width, uint32_t height) {
    return m_traced->beginImage(width, height);
}

void VulkanRenderer::commitTracedImage() {
    m_traced->commitImage();
}

void VulkanRenderer::clearTracedImage() {
    m_traced->clear();
}

bool VulkanRenderer::recordTracedPasses(VkCommandBuffer cmd, const Camera& camera, uint32_t frameSlot,
                                        VkExtent2D extent) {
    HdrTarget& hdr = *m_hdrTarget;
    // The selection outline is the composite's, over whatever the scene pass holds: its mask is
    // drawn from the live scene as ever.
    const bool outlined = m_selectionStyle.outlineOpacity > 0.0f &&
                          m_scene->recordOutlinePass(cmd, camera, frameSlot, *m_outlineMask, /*asyncSort=*/false);

    beginScenePass(cmd, hdr, extent);
    m_traced->record(cmd);                           // the path-traced picture, the pass's whole content
    m_scene->recordOverlays(cmd, camera, frameSlot); // … and the line overlays over it (this writes the camera block)
    // A Gaussian splat scene is not in a path-traced picture — the engine cannot trace against a
    // recorded one — so the viewport lays it over the picture as it lays it over its own shading:
    // the scene's surfaces drawn here as DEPTH alone (the meshes the engine traced, which are the
    // live ones whenever its picture is shown), the splats tested against it in the photo pass.
    if (m_scene->hasSplats()) {
        m_scene->recordSplatOccluders(cmd, frameSlot, /*opaque=*/true, /*fine=*/false);
    }
    vkCmdEndRenderPass(cmd);

    recordPhotoLayer(cmd, camera, frameSlot, hdr, /*asyncSplatSort=*/false);
    return outlined;
}

/**
 * @brief THE FRAME GRAPH: records every pass of one desktop frame, in order, into @p cmd.
 *
 *   1. Key-light SHADOW map (Scene::recordShadowPass — depth-only, its own pass on the ShadowMap;
 *      skipped with no casters, the light matrix then parked on an always-lit projection).
 *   2. Selection OUTLINE mask (Scene::recordOutlinePass — the selected model's silhouette into the
 *      OutlineMask; skipped with no selection, or at an outline opacity of 0).
 *   3. Offscreen HDR SCENE pass (HdrTarget, at the context's MSAA count, in LINEAR HDR):
 *      the HDRI backdrop -> opaque meshes -> transparent meshes (+ wire/hidden-line variants per
 *      shade mode) -> the floor grid -> the line overlays (skeleton, pins, light markers, ortho
 *      floor line) -> with a splat scene, the see-through meshes' depth; resolved into the
 *      sampleable color + specular images.
 *   4. The PHOTO pass (recordPhotoLayer): the Gaussian splats, single-sample, over the resolved
 *      scene depth, into a layer the composite lays over the scene. Run empty (a clear) without
 *      a splat scene.
 *   5. Screen-space SSS blur (H into a scratch target, V back into the HDR resolve) and then BLOOM
 *      (half-res bright-extract + separable blur) — PBR mode only.
 *   6. Swapchain pass (single-sample, no depth): the fullscreen COMPOSITE — HDR + bloom, ACES
 *      when tonemapping, the photo layer, the selection outline over the top — into the acquired
 *      swapchain image; then, for a requested capture, that image copied into a host buffer.
 *
 * Steps 2-5 are recordScenePasses (shared with each VR eye). Two variants take their place:
 *   - THE RENDERED MODE (recordTracedPasses): no shadow map; the scene pass holds the render
 *     engine's path-traced picture with the line overlays over it; the photo pass as ever; no
 *     SSS, no bloom.
 *   - VR MODE, once a stereo frame has rendered: steps 1-5 ran per eye in drawVrFrame, and this
 *     frame is step 6 alone — the composite MIRRORING the left eye's targets.
 *
 * Every pass's inter-pass synchronisation is expressed by its render pass's external
 * dependencies (renderpassbuilder.h), not by barriers here.
 */
void VulkanRenderer::recordCommandBuffer(VkCommandBuffer cmd, uint32_t imageIndex, VkBuffer captureInto) {
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    VK_CHECK(vkBeginCommandBuffer(cmd, &begin));
    m_timer.begin(cmd, m_currentFrame);

    const VkExtent2D extent = m_swapchain->extent();
    const bool pbr = m_scene->isPbr();
    const bool tonemap = pbr && m_scene->lightingSettings().tonemap;
    float outlineWidthPx = 0.0f;
    PostProcess::CompositeOptions composite;
    // The bloom the composite adds: the PBR mode's, or a cartoon Glow. (The mirror shows the eye
    // frame as rendered: with reduced effects there is no bloom in it.)
    bool bloom = sceneBloom(!(m_vr && m_vr->hasFrame && m_vr->reducedEffects), composite.bloomStrength);
    // The engine writes linear values and relies on the swapchain's sRGB STORE for the gamma
    // encode. A surface that offers no sRGB format (vulkanswapchain.cpp's fallback) stores them
    // as they are, so there the composite encodes in the shader — as it does for a UNORM headset.
    composite.encodeSrgb = !isSrgbFormat(m_swapchain->colorFormat());

    if (m_vr && m_vr->hasFrame) {
        // VR MODE: the desktop window is a MIRROR of the headset's left eye (drawVrFrame leaves
        // the eye targets holding it). No scene passes here — the eye frame already rendered
        // them — just the composite, cropped to the window's aspect so the near-square eye
        // image is neither stretched nor letterboxed. (Until the first stereo frame has
        // rendered, the eye targets hold nothing sampleable: the desktop renders itself.)
        composite.fromMirror = true;
        const float eyeAspect = static_cast<float>(m_vr->extent.width) / static_cast<float>(m_vr->extent.height);
        const float windowAspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
        if (windowAspect > eyeAspect) {
            composite.uvScale[1] = eyeAspect / windowAspect; // wider window: crop the eye's top/bottom
            composite.uvOffset[1] = 0.5f * (1.0f - composite.uvScale[1]);
        } else {
            composite.uvScale[0] = windowAspect / eyeAspect; // taller window: crop the sides
            composite.uvOffset[0] = 0.5f * (1.0f - composite.uvScale[0]);
        }
        outlineWidthPx = m_vr->lastOutlined ? m_vr->outlineWidthPx : 0.0f;
        // (The scale the eyes were DRAWN at: the dynamic splat scale is stepped between a headset
        // frame and the desktop's record of its mirror, and read live the mirror sampled the layer
        // at a scale it was not drawn at — misregistered by the step, and past the drawn rectangle
        // into an earlier, larger frame's leftovers when the scale had grown.)
        composite.photoUvScale[0] = m_vr->lastPhotoUvScale[0];
        composite.photoUvScale[1] = m_vr->lastPhotoUvScale[1];
        composite.outlineFromSplats = m_vr->lastOutlineSplat;
    } else if (m_tracedShown && m_traced->hasImage()) {
        // THE RENDERED MODE: the scene pass holds the render engine's path-traced picture (and
        // the line overlays); nothing is rasterized, blurred or bloomed — the picture is what a
        // final render of this view is.
        m_traced->prepare(cmd, m_currentFrame); // (a picture handed over since the last frame: uploaded)
        const bool outlined = recordTracedPasses(cmd, m_camera, m_currentFrame, extent);
        outlineWidthPx = outlined ? kOutlineWidthLogicalPx * m_uiScale : 0.0f;
        m_hdrTarget->photoUvScale(composite.photoUvScale);
        composite.outlineFromSplats = m_scene->selectedIsSplat();
        composite.edgeMode = kSplatEdgeBlend ? m_hdrTarget->coverageMode() : 0;
        bloom = false;
    } else {
        // Key-light shadow pass first (its own depth-only render pass on the shadow map), so the
        // scene pass can sample the fresh map. Also fits this frame's light matrix, which
        // Scene::record() writes into the camera UBO.
        m_scene->recordShadowPass(cmd, m_currentFrame);
        const bool outlined = recordScenePasses(cmd, m_camera, m_currentFrame, *m_hdrTarget, *m_outlineMask,
                                                *m_postProcess, extent);
        outlineWidthPx = outlined ? kOutlineWidthLogicalPx * m_uiScale : 0.0f;
        m_hdrTarget->photoUvScale(composite.photoUvScale);
        composite.outlineFromSplats = m_scene->selectedIsSplat();
        composite.edgeMode = kSplatEdgeBlend ? m_hdrTarget->coverageMode() : 0;
    }

    // --- Swapchain pass: the fullscreen composite (tonemap + bloom add + outline). -------------
    // No clear values: the pass's single color attachment loads DONT_CARE, since the composite's
    // fullscreen triangle overwrites every pixel.
    VkRenderPassBeginInfo presentPass{};
    presentPass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    presentPass.renderPass = m_swapchain->renderPass();
    presentPass.framebuffer = m_swapchain->framebuffer(imageIndex);
    presentPass.renderArea.extent = extent;
    presentPass.clearValueCount = 0;
    presentPass.pClearValues = nullptr;
    vkCmdBeginRenderPass(cmd, &presentPass, VK_SUBPASS_CONTENTS_INLINE);
    setFullViewport(cmd, extent);
    m_postProcess->recordComposite(cmd, tonemap, bloom, outlineWidthPx, composite);
    vkCmdEndRenderPass(cmd);

    if (captureInto != VK_NULL_HANDLE) {
        // FRAME CAPTURE: the pass left the image in its present layout — to a copy source, into the
        // host buffer, and back.
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = m_swapchain->image(imageIndex);
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        barrier.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                             0, nullptr, 0, nullptr, 1, &barrier);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {extent.width, extent.height, 1};
        vkCmdCopyImageToBuffer(cmd, barrier.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, captureInto, 1, &region);
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier.dstAccessMask = 0;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
                             nullptr, 0, nullptr, 1, &barrier);
    }

    m_timer.end(cmd);
    VK_CHECK(vkEndCommandBuffer(cmd));
}

} // namespace pose
