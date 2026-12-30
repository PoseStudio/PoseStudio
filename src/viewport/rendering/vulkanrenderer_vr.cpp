// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanrenderer_vr.cpp
 * @brief VulkanRenderer's VR Mode: the eye-sized chain of targets (beginVr .. endVr) and the
 *        stereo frame (drawVrFrame). See vulkanrenderer.h for the class and the frame graph.
 *
 * The renderer never sees an OpenXR type (the session lives in src/viewport/vr/): it is handed a
 * render pass over the headset's images, an eye size, and per frame two views + two
 * framebuffers. While VR is on, the DESKTOP frame (vulkanrenderer.cpp, recordCommandBuffer)
 * records no scene of its own once a stereo frame exists: it composites a mirror of the left
 * eye's targets, which is why the eyes are drawn right-then-left here.
 *
 * Nothing in this file can be run without a headset: changes to it are verified by reading.
 */

#include "vulkanrenderer.h"

#include "vulkanrenderer_detail.h"

#include "scene.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <utility>

namespace pose {

using namespace rendererdetail;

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
    vr->post = std::make_unique<PostProcess>(m_context, eyeRenderPass, postSources(*vr->hdr, *vr->outline), eyeExtent,
                                             postShaders(shaders));
    vr->toon = std::make_unique<ToonLines>(m_context, vr->post->targetPass(), toonSources(*vr->hdr, *vr->post),
                                           eyeExtent, toonShaders(shaders, m_context));
    vr->post->setOutlineStyle(m_selectionStyle.outlineColor, m_selectionStyle.outlineOpacity);
    if (depthResolve) {
        vr->depthResolve = std::make_unique<DepthResolve>(m_context, eyeDepthRenderPass, vr->hdr->depthInfo(),
                                                          static_cast<uint32_t>(m_context.sampleCount()),
                                                          shaders.get("fullscreen.vert"),
                                                          shaders.get("depthresolve.frag"));
    }

    // The VR frame's fence, then its command buffer — the buffer LAST of everything here that can
    // throw: it is a raw handle out of the renderer's pool (freed by endVr), and a throw after its
    // allocation would leave it allocated there, a failed start after another, for the renderer's
    // life. Everything before it is an RAII member of `vr`.
    vr->fence = makeSignalledFence(m_context.device());
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = m_commandPool.get();
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VK_CHECK(vkAllocateCommandBuffers(m_context.device(), &ai, &vr->cmd));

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
    // No image backdrop in a headset: a picture fixed to the eye is no backdrop to a head that
    // turns (and the mirror shows the eye as the headset sees it).
    struct BackdropHold {
        bool& held;
        explicit BackdropHold(bool& h) : held(h) { held = true; }
        ~BackdropHold() { held = false; }
    } backdropHold(m_backdropHeld);
    // Nor a camera's headlamp (headlamp.h): the headset's eyes are no scene camera.
    struct HeadlampHold {
        Scene& scene;
        explicit HeadlampHold(Scene& s) : scene(s) { scene.setHeadlampHeld(true); }
        ~HeadlampHold() { scene.setHeadlampHeld(false); }
    } headlampHold(*m_scene);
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
        outlined = recordScenePasses(cmd, eyeCamera, static_cast<uint32_t>(eye),
                                     SceneTargets{*m_vr->hdr, *m_vr->outline, *m_vr->post, *m_vr->toon}, m_vr->extent,
                                     post, /*asyncSplatSort=*/true);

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
        if (eyeDepthFramebuffers != nullptr && eyeDepthFramebuffers[eye] != VK_NULL_HANDLE && m_vr->depthResolve) {
            m_vr->depthResolve->record(cmd, eyeDepthFramebuffers[eye], m_vr->extent);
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

} // namespace pose
