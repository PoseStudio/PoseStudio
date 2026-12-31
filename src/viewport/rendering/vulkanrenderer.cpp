// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanrenderer.cpp
 * @brief VulkanRenderer's first translation unit: construction, the frame loop (acquire ->
 *        record -> submit -> present), the swapchain rebuild, and THE FRAME GRAPH —
 *        recordCommandBuffer and the scene passes it shares with VR Mode and the offscreen
 *        renders. See vulkanrenderer.h.
 *
 * ONE class over three files: this one; vulkanrenderer_vr.cpp (VR Mode: the eye chain and the
 * stereo frame); vulkanrenderer_offscreen.cpp (the pictures read back from the GPU: a render's
 * Gaussian splat layers, a Cartoon render). What the three share — the nested types, the builders
 * of a post chain's inputs, beginScenePass — is in vulkanrenderer_detail.h.
 */

#include "vulkanrenderer.h"

#include "vulkanrenderer_detail.h"
#include "scene/colorlut.h" // ColorLut (the color grading table the post chain is handed)

#include "tracedview.h"
#include "toonsettings.h"
#include "vulkanbuffer.h"
#include "vulkanswapchain.h"

#include "backdroplayer.h"
#include "grid.h"
#include "model.h" // takeModels / putModels hand whole models over
#include "scene.h"

#include "bloompasses.h" // bloomHeightScale: the bloom's width in a picture taller than 1080
#include "envlever.h" // envSet, envOr: the two diagnostic levers below

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <utility>

namespace pose {

using namespace rendererdetail;

namespace {
// POSESTUDIO_NO_BLOOM=1: the bloom chain off (the PBR mode's bloom and the cartoon mode's Glow) —
// a diagnostic, for telling what of a bright picture is the bloom's and what the surface's own.
// (It was made for Gaussian splat captures while they were drawn into the HDR image; they go to
// the display-referred photo layer since 2026-11-05 and nothing of a capture blooms any more.)
const bool kNoBloom = envSet("POSESTUDIO_NO_BLOOM");
/// POSESTUDIO_SPLAT_SCALE=<0.25..1>: the DESKTOP photo layer's size as a share of the viewport
/// (hdrtarget.h) — the measuring lever for what the headset's splat scale buys; 1 as shipped.
const float kDesktopSplatScale = envOr("POSESTUDIO_SPLAT_SCALE", 1.0f);

/// THE CARTOON RENDERER'S GLOW: the luminance (of its display-referred colors) where the bloom
/// starts, and how much of the bloom target a Glow of 1 adds.
constexpr float kCartoonGlowThreshold = 0.45f;
constexpr float kCartoonGlowStrength = 0.9f;

/// The cartoon lines as ToonLines draws them into a target @p heightPx pixels high: the scene's
/// settings, with what is sized in pixels of a 1080-pixel-high picture scaled to this one.
ToonLines::Settings toonLinesFor(const ToonSettings& toon, float heightPx, const Camera& camera) {
    const float         scale = toonPixelScale(heightPx);
    ToonLines::Settings lines;
    // (The camera's depth terms: the outlines are found in the scene's depth, sample by sample,
    // and a stored depth has to become the distance again — toonedge.frag's lineDepth.)
    lines.depthA = camera.projection()[2][2];
    lines.depthB = camera.projection()[3][2];
    lines.orthoScale = camera.orthoDepthScale(); // the very number the scene pass records with (cameraubo.cpp)
    const glm::vec3     ink = toonInk(toon); // (greyed with a Saturation under 1)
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

UniqueSemaphore makeSemaphore(VkDevice device) {
    VkSemaphoreCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkSemaphore semaphore = VK_NULL_HANDLE;
    VK_CHECK(vkCreateSemaphore(device, &info, nullptr, &semaphore));
    return UniqueSemaphore(device, semaphore);
}

} // namespace

VulkanRenderer::VulkanRenderer(VulkanContext& context, VkExtent2D initialExtent,
                               std::string shaderDir)
    : m_context(context), m_timer(context, static_cast<uint32_t>(kMaxFramesInFlight) + 1),
      m_windowExtent(initialExtent) {
    // Every compiled shader is read up front: a missing .spv fails here with one clear message
    // (the usual cause is the shader-compile build step not having run) rather than partway
    // through pipeline construction. The blobs are kept: VR Mode and the offscreen renders build
    // further chains of targets from them later (beginVr, renderSplatLayers, renderCartoon).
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
    m_scene->buildCardCutoutPipeline(m_hdrTarget->renderPass(), shaders.get("mesh.vert"), shaders.get("meshcutout.frag"));
    m_scene->buildShadowCutoutPipeline(shaders.get("shadowcutout.vert"), shaders.get("shadowcutout.frag"));
    m_scene->buildOutlineCutoutPipeline(m_outlineMask->renderPass(), shaders.get("mesh.vert"), shaders.get("outlinecutout.frag"));

    // The grid samples the scene's shadow map (ground/contact shadow) through the scene-wide
    // set 3, so its pipeline is built against that layout — Scene must exist first.
    m_grid = std::make_unique<Grid>(m_context, m_hdrTarget->renderPass(),
                                    shaders.get("grid.vert"), shaders.get("grid.frag"),
                                    m_scene->iblSetLayout());

    // The Rendered mode's picture is drawn in the HDR scene pass (its pass object outlives resizes).
    m_traced = std::make_unique<TracedView>(m_context, m_hdrTarget->renderPass(), shaders.get("fullscreen.vert"),
                                            shaders.get("traced.frag"));

    // The image backdrop is drawn first in the HDR scene pass. It reads the scene's camera block
    // and shadow map (the floor's shadow on the picture), and in the Rendered mode lays the
    // engine's picture over itself (the traced view's set).
    m_backdrop = std::make_unique<BackdropLayer>(m_context, m_hdrTarget->renderPass(), shaders.get("backdropimage.vert"),
                                                 shaders.get("backdropimage.frag"), m_scene->cameraSetLayout(),
                                                 m_scene->iblSetLayout(), shaders.get("backdroptraced.frag"),
                                                 m_traced->setLayout());

    // The post chain over the two, and the cartoon mode's line passes beside it (they borrow its
    // scratch target): see vulkanrenderer_detail.h for what feeds what.
    m_postProcess = std::make_unique<PostProcess>(m_context, m_swapchain->renderPass(),
                                                  postSources(*m_hdrTarget, *m_outlineMask), m_swapchain->extent(),
                                                  postShaders(shaders));
    m_toonLines = std::make_unique<ToonLines>(m_context, m_postProcess->targetPass(),
                                              toonSources(*m_hdrTarget, *m_postProcess), m_swapchain->extent(),
                                              toonShaders(shaders, m_context));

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
    m_toonLines.reset(); // (it borrows the post chain's scratch target and pass)
    m_postProcess.reset();
    m_traced.reset();
    m_backdrop.reset();
    m_grid.reset();
    m_scene.reset();
    m_outlineMask.reset();
    m_hdrTarget.reset();
    m_swapchain.reset();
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

bool VulkanRenderer::addModel(const ModelData& data, int attachTo) {
    return m_scene->addModel(data, attachTo);
}

void VulkanRenderer::addSplatModel(const SplatData& data, const glm::mat4& transform) {
    m_scene->addSplatModel(data, transform);
}

void VulkanRenderer::addNullModel() {
    m_scene->addNullModel();
}

void VulkanRenderer::deleteModel(std::size_t index) {
    // The model's buffers and descriptor sets may be referenced by command buffers still in
    // flight; wait for the device to finish before the scene frees them.
    vkDeviceWaitIdle(m_context.device());
    m_scene->removeModel(index);
}

std::vector<std::unique_ptr<Model>> VulkanRenderer::takeModels(const std::vector<int>& indices) {
    vkDeviceWaitIdle(m_context.device()); // same in-flight-frame guard as deleteModel
    return m_scene->takeModels(indices);
}

void VulkanRenderer::putModels(const std::vector<int>& indices, std::vector<std::unique_ptr<Model>>& models) {
    m_scene->putModels(indices, models);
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
    // The offscreen HDR target, the outline mask, the post chain's targets and the cartoon lines'
    // track the swapchain size — rebuilt in dependency order (the device is idle here).
    m_hdrTarget->resize(extent);
    m_outlineMask->resize(extent);
    m_postProcess->resize(extent, postSources(*m_hdrTarget, *m_outlineMask));
    m_toonLines->resize(extent, toonSources(*m_hdrTarget, *m_postProcess));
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
        captureBuffer = makeReadbackBuffer(m_context,
                                           static_cast<VkDeviceSize>(captureExtent.width) * captureExtent.height * 4);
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

void VulkanRenderer::setCameraLook(const CameraLook& look) {
    const bool newLut = look.lut != m_cameraLook.lut;
    m_cameraLook = look;
    if (newLut && m_postProcess) {
        // THE COLOR LUT is a texture of the post chain's: replaced with nothing in flight.
        vkDeviceWaitIdle(m_context.device());
        try {
            m_postProcess->setLut(look.lut ? look.lut->rgb.data() : nullptr, look.lut ? look.lut->size : 0);
        } catch (const VulkanError&) {
            m_postProcess->setLut(nullptr, 0); // (no room for it: the picture goes without)
        }
    }
}

bool VulkanRenderer::photoGlow() const {
    return !kNoBloom && m_scene->isPbr() && m_cameraLook.glows();
}

bool VulkanRenderer::sceneBloom(bool postEffects, float& strength) const {
    if (kNoBloom || !postEffects) {
        return false;
    }
    if (m_scene->isPbr()) {
        // THE POST PROCESSING'S BLOOM (scene/postsettings.h, carried by the look): its strength
        // is the composite's, and none at all at 0.
        strength = m_cameraLook.bloom;
        return m_cameraLook.blooms();
    }
    if (m_scene->isCartoon() && m_scene->toonSettings().glow > 0.0f) {
        strength = m_scene->toonSettings().glow * kCartoonGlowStrength;
        return true;
    }
    return false;
}

bool VulkanRenderer::recordScenePasses(VkCommandBuffer cmd, const Camera& camera, uint32_t frameSlot,
                                       const SceneTargets& targets, VkExtent2D extent, bool postEffects,
                                       bool asyncSplatSort, bool picture, const glm::vec3* clearOverride,
                                       bool extractBloom) {
    HdrTarget&   hdr = targets.hdr;
    OutlineMask& outline = targets.outline;
    PostProcess& post = targets.post;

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
    // THE IMAGE BACKDROP first of all (in place of the clear, the paper's included) — not in a
    // transparent render's two draws (a clear named by the caller): the backdrop is left out of
    // a picture whose background is to be nothing.
    const bool backdropDrawn = clearOverride == nullptr && recordBackdrop(cmd, extent, clearColor, frameSlot, /*floorShadow=*/true);

    // Imported meshes (opaque, depth test+write) and the grid — a transparent overlay that
    // depth-tests against scene geometry and blends; the scene's set 3 + light matrix + shadow
    // dials feed its PCSS ground shadow — drawn by the Scene BETWEEN its solid surfaces and its
    // see-through ones (Scene::record's @p underSeeThrough: a hair's soft fringe, a pane of glass
    // write no depth, and the grid drawn after them was laid over them).
    // (… and the PBR mode's panorama backdrop likewise: drawn by Scene::record, held back there.)
    const LightingSettings& lighting = m_scene->lightingSettings();
    // (A picture's floor is its shadow alone: the grid's lines are the viewport's.) Over an image
    // backdrop no grid at all: the backdrop has laid the floor's shadow on its picture itself, in
    // the picture's own light (backdropimage.frag says why). Not in an orthographic SIDE view
    // (Camera::floorEdgeOn): the floor is seen exactly edge-on, every eye ray is level and meets
    // the plane nowhere — the grid's full-screen quad would be rasterized to discard every
    // fragment. The line overlay draws the floor as the one line it is.
    std::function<void()> drawGrid;
    if (!camera.floorEdgeOn() && !backdropDrawn) {
        drawGrid = [&]() {
            m_grid->record(cmd, camera, m_scene->iblSet(), m_scene->lightViewProj(),
                           glm::vec4(lighting.shadowIntensity, lighting.shadowSoftness,
                                     lighting.shadowReach, picture ? 1.0f : 0.0f));
        };
    }
    m_scene->setEnvironmentBackdropHeld(clearOverride != nullptr);
    m_scene->record(cmd, camera, frameSlot, drawGrid);
    m_scene->setEnvironmentBackdropHeld(false);
    // The line overlays LAST of the lines: markers and the skeleton are drawn over the grid and
    // its contact shadow, never under them (a pin on an ankle stood in the foot's shadow, and the
    // grid's lines ran across a light's marker near the floor). Nothing for a picture: the scene
    // is in a clean frame then.
    m_scene->recordLineOverlay(cmd, camera, frameSlot);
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
    // the scene's color (toonlines.h), then its Glow — the bloom chain over the display-referred
    // picture, from a lower threshold. ------------------------------------------------------
    if (cartoon) {
        if (toon.lines && m_scene->hasMeshes()) {
            targets.toon.record(cmd, toonLinesFor(toon, static_cast<float>(extent.height), camera));
        }
        float glow = 0.0f;
        if (extractBloom && sceneBloom(postEffects, glow)) {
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
        if (extractBloom && photoGlow()) {
            // … then the GLOW of the diffused image: the post processing's bloom and halation,
            // from its threshold, each as wide as its radius says in a picture of this height.
            post.recordGlow(cmd, glowOf(m_cameraLook, static_cast<float>(extent.height)));
        }
    }
    // --- IMAGE ENHANCEMENT's two blurred copies of the finished scene (clarity, texture, dehaze:
    // every shade mode; only where the look asks for them). --------------------------------------
    if (m_cameraLook.details()) {
        post.recordDetail(cmd, bloomHeightScale(static_cast<float>(extent.height)), kDetailLargeRadius);
    }
    return outlined;
}

void VulkanRenderer::setBackdropImage(const DecodedImagePtr& image) {
    if (!m_backdrop) {
        return;
    }
    vkDeviceWaitIdle(m_context.device()); // (the texture it replaces may be in a frame in flight)
    m_backdrop->setImage(image);
}

bool VulkanRenderer::frameBackdropShown() const {
    if (!m_backdrop || !m_scene) {
        return false;
    }
    const int mode = m_scene->lightingSettings().backdropMode;
    return mode == kBackdropColor || (mode == kBackdropImage && m_backdrop->hasImage());
}

bool VulkanRenderer::recordBackdrop(VkCommandBuffer cmd, VkExtent2D extent, const glm::vec3& flat, uint32_t frameSlot,
                                    bool floorShadow, VkDescriptorSet tracedSet) {
    if (m_backdropHeld || !frameBackdropShown()) {
        return false;
    }
    const LightingSettings& lighting = m_scene->lightingSettings();
    const backdrop::Placement place = backdrop::placementOf(lighting, m_backdrop->imageWidth(), m_backdrop->imageHeight(),
                                                            static_cast<float>(extent.width), static_cast<float>(extent.height));
    // The cartoon renderer's Saturation below 100 greys the whole picture — its ink and paper, and
    // the picture in place of the paper with them (above 100 it is the surfaces' alone).
    const float frameSaturation = m_scene->isCartoon() ? std::min(m_scene->toonSettings().saturation, 1.0f) : 1.0f;
    const bool  aces = m_scene->isPbr() && lighting.tonemap;
    const glm::vec4 shadow(lighting.shadowIntensity, lighting.shadowSoftness, lighting.shadowReach, floorShadow ? 1.0f : 0.0f);
    // The COLOR backdrop is the same draw with its fill in the picture's place.
    backdrop::ColorFill fill;
    const bool          color = lighting.backdropMode == kBackdropColor;
    if (color) {
        fill = backdrop::colorFillOf(lighting, static_cast<float>(extent.width), static_cast<float>(extent.height), frameSaturation);
    }
    m_backdrop->record(cmd, place, backdrop::adjustOf(lighting, frameSaturation), aces, flat, m_scene->cameraSet(frameSlot),
                       m_scene->iblSet(), shadow, color ? &fill : nullptr, tracedSet);
    return true;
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
    // The image backdrop under the picture: with one, the engine renders over NOTHING (its floor's
    // shadow kept as coverage — vulkanwindow_traced.cpp) and its picture is laid over the
    // backdrop by its coverage, in linear light, as a final render's composite lays it.
    // (Its own floor shadow only while no picture of the engine's is there: the engine's shadow
    // is in the picture's coverage.)
    const glm::vec3 grey(kViewportGreyLinear[0], kViewportGreyLinear[1], kViewportGreyLinear[2]);
    const bool overBackdrop = m_traced->ready()
                                  ? recordBackdrop(cmd, extent, grey, frameSlot, /*floorShadow=*/false, m_traced->set())
                                  : recordBackdrop(cmd, extent, grey, frameSlot, /*floorShadow=*/true);
    if (!overBackdrop) {
        m_traced->record(cmd, /*overBackdrop=*/false); // the path-traced picture, the pass's whole content
    }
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
 *   5. What the shade mode adds over the resolved scene:
 *      a. the PBR mode — the screen-space SSS blur (across into a scratch target, down back into
 *         the HDR resolve) and then BLOOM (half-res bright-extract + separable blur);
 *      b. THE CARTOON SHADED MODE — the cartoon LINES (ToonLines: found in what the scene pass
 *         recorded beside the picture, widened, blended into the HDR resolve) and then the GLOW
 *         (the same bloom chain, from a lower threshold, with a Glow above 0);
 *      c. every other mode — nothing.
 *   6. Swapchain pass (single-sample, no depth): the fullscreen COMPOSITE — HDR + bloom, ACES
 *      when tonemapping, the photo layer, the selection outline over the top — into the acquired
 *      swapchain image; then, for a requested capture, that image copied into a host buffer.
 *
 * Steps 2-5 are recordScenePasses (shared with each VR eye and with a Cartoon render). Three
 * variants take their place:
 *   - THE RENDERED MODE (recordTracedPasses): no shadow map; the scene pass holds the render
 *     engine's path-traced picture with the line overlays over it; the photo pass as ever; no
 *     SSS, no bloom.
 *   - VR MODE, once a stereo frame has rendered: steps 1-5 ran per eye in drawVrFrame
 *     (vulkanrenderer_vr.cpp), and this frame is step 6 alone — the composite MIRRORING the left
 *     eye's targets.
 *   - A PICTURE (renderCartoon, vulkanrenderer_offscreen.cpp — not a frame at all): steps 1-5
 *     with `picture` set and the Scene in a clean frame (no outline mask, no grid lines, no
 *     overlays, no GPU timing) into throwaway targets of the picture's size, and step 6 into a
 *     linear image that is read back instead of presented.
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
    composite.encodeSrgb = !m_swapchain->storesSrgb();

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
        // the line overlays); nothing is rasterized or blurred — the picture is what a final
        // render of this view is, and it BLOOMS as a final render does (the post processing's
        // bloom, made of the traced picture by the same chain).
        m_traced->prepare(cmd, m_currentFrame); // (a picture handed over since the last frame: uploaded)
        const bool outlined = recordTracedPasses(cmd, m_camera, m_currentFrame, extent);
        outlineWidthPx = outlined ? kOutlineWidthLogicalPx * m_uiScale : 0.0f;
        m_hdrTarget->photoUvScale(composite.photoUvScale);
        composite.outlineFromSplats = m_scene->selectedIsSplat();
        composite.edgeMode = kSplatEdgeBlend ? m_hdrTarget->coverageMode() : 0;
        bloom = !kNoBloom && m_cameraLook.blooms();
        composite.bloomStrength = m_cameraLook.bloom;
        if (photoGlow()) {
            m_postProcess->recordGlow(cmd, glowOf(m_cameraLook, static_cast<float>(extent.height)));
        }
        if (m_cameraLook.details()) {
            m_postProcess->recordDetail(cmd, bloomHeightScale(static_cast<float>(extent.height)), kDetailLargeRadius);
        }
    } else {
        // Key-light shadow pass first (its own depth-only render pass on the shadow map), so the
        // scene pass can sample the fresh map. Also fits this frame's light matrix, which
        // Scene::record() writes into the camera UBO.
        m_scene->recordShadowPass(cmd, m_currentFrame);
        const bool outlined = recordScenePasses(
            cmd, m_camera, m_currentFrame, SceneTargets{*m_hdrTarget, *m_outlineMask, *m_postProcess, *m_toonLines},
            extent);
        outlineWidthPx = outlined ? kOutlineWidthLogicalPx * m_uiScale : 0.0f;
        m_hdrTarget->photoUvScale(composite.photoUvScale);
        composite.outlineFromSplats = m_scene->selectedIsSplat();
        composite.edgeMode = kSplatEdgeBlend ? m_hdrTarget->coverageMode() : 0;
    }

    if (!composite.fromMirror) {
        // The camera's white balance and the post processing (composite.frag): the lens and the
        // grain, and the picture's finish — with the glow's and the detail's shares only where
        // their passes ran for this frame.
        lookInto(composite, m_cameraLook, photoGlow(), m_cameraLook.details());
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
