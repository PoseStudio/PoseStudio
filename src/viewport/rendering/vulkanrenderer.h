// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanrenderer.h
 * @brief The frame orchestrator: command buffers, frame synchronisation, the screen-sized
 *        targets, and the acquire -> record -> submit -> present loop that runs the frame graph.
 *
 * This is the one file in rendering/ that sits ABOVE scene/ — it owns the Scene and the Grid and
 * is allowed to include their headers; every other rendering/ file stays below the scene layer.
 * Owns the swapchain and everything that depends on the surface (the offscreen HDR target, the
 * outline mask, the post chain), drives one frame per drawFrame() call, and transparently
 * rebuilds those when the window resizes or the surface goes out of date.
 *
 * A frame (recordCommandBuffer) is a fixed sequence of passes: the key-light SHADOW map -> the
 * selection OUTLINE mask (only with a selection) -> the offscreen HDR SCENE pass at the context's
 * MSAA count (backdrop, meshes, grid, overlays, resolved to a sampleable RGBA16F image plus a
 * separate specular image) -> the PHOTO pass (Gaussian splats, single-sample, over the resolved
 * scene depth) -> in the PBR mode the screen-space SSS blur and BLOOM, in the CARTOON SHADED mode
 * the cartoon LINES (found in what the scene pass recorded, blended into its color) and the Glow
 * (the bloom chain from a lower threshold) -> the single-sample swapchain pass, whose sole draw
 * is the fullscreen COMPOSITE (tonemap + bloom + the photo layer + outline). Three variants
 * replace part of that: the RENDERED mode draws the render engine's path-traced picture as the
 * scene pass's content (recordTracedPasses); in VR Mode the scene passes run once per eye into
 * eye-sized targets (drawVrFrame) while the desktop frame only composites a MIRROR of the left
 * eye; and an OFFSCREEN render (renderSplatLayers, renderCartoon) records the same passes into
 * throwaway targets of the picture's own size and reads the result back. Sync is per
 * frame-in-flight (kMaxFramesInFlight) for the acquire semaphore and fence, per swapchain image
 * for the render-finished semaphore.
 *
 * ONE CLASS, THREE TRANSLATION UNITS (the project's convention for a class this size):
 *   vulkanrenderer.cpp            construction and destruction, the frame loop (drawFrame, the
 *                                 swapchain rebuild, the frame capture) and THE FRAME GRAPH:
 *                                 recordCommandBuffer, recordScenePasses, recordPhotoLayer,
 *                                 recordTracedPasses; the small setters.
 *   vulkanrenderer_vr.cpp         VR Mode: beginVr / endVr / setVrSplatScale / drawVrFrame.
 *   vulkanrenderer_offscreen.cpp  the pictures read back from the GPU: renderSplatLayers,
 *                                 renderCartoon.
 *   vulkanrenderer_detail.h       what the three share (private: nothing else includes it) — the
 *                                 nested VrTargets / SceneTargets, the builders of a post chain's
 *                                 inputs, beginScenePass.
 *
 * THREADING: every member is called on ONE thread (the GUI thread, by VulkanWindow), and the
 * calls that record or submit — drawFrame, drawVrFrame, the offscreen renders, beginVr / endVr,
 * addModel / deleteModel — are never nested in one another.
 *
 * Like the rest of rendering/, this is intentionally Qt-free — it takes a plain
 * std::string shader directory — so the only Qt coupling in the whole viewport lives in
 * VulkanWindow / ViewportWidget.
 */

#ifndef VULKANRENDERER_H
#define VULKANRENDERER_H

#include "camera.h"
#include "cameralook.h"
#include "decodedimage.h"
#include "gpuframetimer.h"
#include "selectionstyle.h"
#include "vreyeview.h"
#include "vulkancommon.h"
#include "vulkanhandles.h"

#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <vector>

namespace pose {

class VulkanContext;
class VulkanSwapchain;
class HdrTarget;
class OutlineMask;
class PostProcess;
class ToonLines;
class ShaderLibrary;
class TracedView;
struct SplatData;
class Grid;
class BackdropLayer;
class Scene;
class Model;
struct ModelData;
struct BakedEnvironment;

/**
 * @class VulkanRenderer
 * @brief Renders frames for one window surface and manages its frame lifecycle.
 */
class VulkanRenderer {
public:
    /**
     * @param context      The device layer (must outlive the renderer).
     * @param initialExtent Window size in physical pixels at construction.
     * @param shaderDir    Directory holding the compiled *.spv files (see CMake).
     */
    VulkanRenderer(VulkanContext& context, VkExtent2D initialExtent, std::string shaderDir);
    ~VulkanRenderer();

    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    /// Records and presents one frame. Cheaply no-ops while the window is zero-sized
    /// (e.g. minimised). Recreates the swapchain on its own when needed. Returns true when the
    /// caller should schedule one more frame (the swapchain was just rebuilt, or this frame was
    /// skipped mid-rebuild, so what's on screen doesn't yet reflect the current state) — the
    /// window renders on demand, not continuously, so this is the only self-rearm signal.
    bool drawFrame();

    /// A frame as presented, read back from the GPU: tightly packed 8-bit RGBA or BGRA rows, top
    /// row first, already display-encoded (the swapchain is an sRGB format).
    struct CapturedFrame {
        uint32_t                   width = 0;
        uint32_t                   height = 0;
        bool                       bgra = false;
        std::vector<unsigned char> pixels;
    };
    /// FRAME CAPTURE (the scripted test runner's eyes, VulkanWindow's script): the NEXT drawFrame()
    /// copies its composited swapchain image into host memory and waits for it — takeCapture()
    /// then hands it over. It reads what was rendered, not the desktop: an occluded window
    /// captures as well as a visible one. False from takeCapture when no capture is ready (none
    /// asked for, the swapchain is not readable, or the frame was skipped by a rebuild).
    void requestCapture() { m_captureRequested = true; }
    bool takeCapture(CapturedFrame& out);

    /// THE GAUSSIAN SPLATS AS LAYERS OF A RENDER. A path tracer cannot trace against a splat
    /// scene — it is a recorded picture — so a render takes the capture as the viewport draws
    /// it, at the render's own size, and composites (RenderSession): tightly packed RGBA floats,
    /// top row first, PREMULTIPLIED color with the coverage in alpha, DISPLAY-referred (the
    /// colors as the capture was trained, never touched by the scene's lighting).
    struct SplatLayers {
        uint32_t           width = 0;
        uint32_t           height = 0;
        std::vector<float> all;   ///< every splat, nothing in front of them: the PLATE the render stands on
        std::vector<float> front; ///< only the splats in FRONT of the scene's surfaces (and of the floor): laid back over the render
    };
    /// Draws them, offscreen, through the viewport camera as a picture of @p width × @p height
    /// frames it (the camera's height kept, as a render keeps it) and reads them back; blocks
    /// until the GPU has. The FRONT layer is depth-tested against every mesh as posed — the
    /// see-through ones from a twelfth of coverage — and, with @p cutAtFloor, holds nothing
    /// beyond the level plane at @p floorHeight: what lies under that plane is the floor the
    /// render's shadows fall on, and belongs to the plate. False without a splat scene. Throws
    /// VulkanError when the device cannot hold targets of that size.
    /// THE CONTRACT OF AN OFFSCREEN RENDER (this and renderCartoon): call it on the GUI thread,
    /// BETWEEN frames — never from inside drawFrame / drawVrFrame, never while a frame is being
    /// recorded. It waits for the device to go idle first, and for its length FRAME SLOT 0's
    /// camera block, pose buffers and splat order are the picture's (the next frame writes its
    /// own again); it builds targets of the picture's size and frees them before it returns.
    bool renderSplatLayers(uint32_t width, uint32_t height, bool cutAtFloor, float floorHeight, SplatLayers& out);

    /// A CARTOON RENDER (toonsettings.h): the scene as the cartoon renderer draws it — the
    /// "Cartoon Shaded" mode's own passes, whatever mode the viewport shows — as a PICTURE:
    /// no grid lines, no overlays, no selection marks. Tightly packed LINEAR RGBA floats, top
    /// row first; with a transparent background the color is premultiplied by the coverage in
    /// alpha (the backdrop left out; the floor's shadow kept as coverage), else alpha is 1.
    /// A Glow is in the color and never in the alpha: where it spills past the figure it is
    /// light ADDED over whatever the picture is laid on (color above 0 at a coverage of 0).
    struct CartoonImage {
        uint32_t           width = 0;
        uint32_t           height = 0;
        int                supersample = 1; ///< the factor it was drawn at (may be less than asked: see renderCartoon)
        std::vector<float> rgba;
        /// THE COMPARISON (the Render window's Compare): the same view drawn as the viewport's
        /// PBR Shaded mode draws it, at the same size and supersampling, laid out as `rgba`.
        /// Opaque: the composite's own output — display-referred, its tonemap applied, shown
        /// through the sRGB curve alone (`comparisonTonemap` false). Transparent: the scene's
        /// LINEAR light before the tonemap, premultiplied by its coverage in alpha, the backdrop
        /// left out — shown as a transparent engine render is, through the ACES fit where the
        /// scene's tonemap is on (`comparisonTonemap`). Empty where it was not asked for.
        std::vector<float> comparison;
        bool               comparisonTonemap = false;
        /// THE PICTURE BEFORE POST PROCESSING (the Render window's Compare on its Post Processing
        /// tab): the same cartoon picture drawn through the look renderCartoon's @p unprocessed
        /// names, laid out and encoded as `rgba`. Empty where it was not asked for, or could not
        /// be drawn.
        std::vector<float> unprocessed;
    };
    /// Draws it, offscreen, through the viewport camera as a picture of @p width × @p height
    /// frames it (the camera's height kept), at @p supersample times that size each way and
    /// averaged down in linear light — the lines' and the cut cards' antialiasing; blocks until
    /// the GPU has. Everything sized "in pixels of a 1080-pixel-high picture" (the lines, the
    /// shadow's pattern) scales with the picture, so a render has the viewport's proportions at
    /// any size. Where the device cannot hold targets of the supersampled size the factor is
    /// lowered (@p out.supersample says to what); throws VulkanError when it cannot at 1 either.
    /// False for an empty size. An offscreen render: renderSplatLayers' contract applies (the GUI
    /// thread, between frames; the device is waited for; frame slot 0 is the picture's). The
    /// scene is put into the cartoon mode and a clean frame for the picture's length and put
    /// back, whatever the outcome. @p comparison also draws CartoonImage::comparison (the PBR
    /// Shaded mode's picture of the same view: one more draw of the scene, in a submit of its own).
    /// THE PICTURE'S LOOK is @p look where one is given — a render's: the camera's white balance
    /// and fisheye with the scene's post processing, which the viewport's own look leaves out —
    /// else the viewport's (cameraLook()); the viewport's is put back afterwards. @p unprocessed
    /// also draws CartoonImage::unprocessed through that look (the post processing switched off).
    bool renderCartoon(uint32_t width, uint32_t height, int supersample, bool transparent, CartoonImage& out,
                       bool comparison = false, const CameraLook* look = nullptr, const CameraLook* unprocessed = nullptr);

    /// Records the new physical-pixel size; the actual swapchain rebuild is deferred to
    /// the next drawFrame() so a burst of resize events coalesces into one rebuild.
    void notifyResize(VkExtent2D newExtent);

    /// Uploads an already-parsed model (geometry + decoded textures) to the scene. Call from the
    /// GUI thread (the upload blocks briefly). Throws on Vulkan failure. Parsing + image decoding
    /// happen in the Qt layer (VulkanWindow), keeping this core free of file/codec concerns.
    /// False — nothing added — for data with nothing to draw (Scene::addModel). @p attachTo is the
    /// scene index of the figure a wearable is ATTACHED to (Scene::addModel), -1 for none.
    bool addModel(const ModelData& data, int attachTo = -1);
    /// Uploads a Gaussian splat scene (splatcloud.h) as a static model at @p transform.
    void addSplatModel(const SplatData& data, const glm::mat4& transform);
    /// Adds a null to the scene (Scene::addNullModel).
    void addNullModel();

    /// Removes the model at @p index from the scene, waiting for the GPU to go idle first so its
    /// buffers/descriptors aren't freed while an in-flight frame still references them.
    void deleteModel(std::size_t index);
    /// Scene::takeModels after the device has gone idle (the models' buffers may be referenced by
    /// frames in flight; once taken they are drawn by none), and Scene::putModels: a delete that
    /// can be undone keeps its models alive meanwhile.
    std::vector<std::unique_ptr<Model>> takeModels(const std::vector<int>& indices);
    void                                putModels(const std::vector<int>& indices, std::vector<std::unique_ptr<Model>>& models);

    /// Removes EVERY model (selection + active figure reset), with the same device-wait policy as
    /// deleteModel — File → New and Open start from this.
    void clearModels();

    /// The scene: selection, picking, shade mode, lighting dials, and the whole posing API
    /// (joints, full-body IK, pins, pose snapshots and files) are called on it directly — the
    /// renderer adds no policy of its own to any of them. Only the operations that DO (a device
    /// wait before freeing, the camera framing, the environment upload) stay as renderer methods.
    Scene&       scene() { return *m_scene; }
    const Scene& scene() const { return *m_scene; }
    /// Scale for screen-space UI sizes rendered by the engine (the selection outline's width):
    /// the window's device pixel ratio, so a 2px outline stays 2 LOGICAL pixels on a HiDPI
    /// display. Defaults to 1.
    void setUiScale(float scale) { m_uiScale = scale; }

    /// How the selection is marked (selectionstyle.h; Preferences → Selection): the outline's
    /// color and opacity go to the composite of the desktop chain and of VR Mode's, the joint
    /// highlight's to the Scene's camera block. Takes effect at the next frame; at an outline
    /// opacity of 0 the outline's mask pass is skipped altogether.
    void setSelectionStyle(const SelectionStyle& style);
    /// THE PICTURE'S LOOK (scene/cameralook.h): the white balance and fisheye of the scene camera
    /// the viewport looks through, and the scene's post processing — the lens effects, the film
    /// grain and the bloom. The desktop's composite and a Cartoon render's draw the picture
    /// through it (composite.frag); a VR eye and the mirror take its BLOOM alone. Until the
    /// window has set one the look is a default one: nothing, and no bloom.
    /// (A look with another color LUT uploads it: the device is made idle for that.)
    void              setCameraLook(const CameraLook& look);
    const CameraLook& cameraLook() const { return m_cameraLook; }

    /// Exposed so the window's input handlers can drive the view (orbit/pan/dolly).
    Camera& camera() { return m_camera; }

    /// "Frame selected": aims the camera at the selected model (every model, with no selection)
    /// and backs off so its bounds fill the view, keeping the orbit angles. False with nothing
    /// to frame (the camera is left alone).
    bool frameSelected();

    /// Uploads a CPU-baked lighting environment (SH + prefiltered specular; see bakeEnvironment) and
    /// swaps it in. The bake is done off the render thread by the Qt layer — keeping both the CPU work
    /// and the image codec out of this core. No-op if the scene doesn't exist yet.
    void applyBakedEnvironment(const BakedEnvironment& baked);

    // --- THE RENDERED MODE (rendering/tracedview.h) ---------------------------------------------
    /// The path-traced picture of the scene from now on, written in place (TracedView::beginImage
    /// / commitImage): the buffer for @p width × @p height linear RGBA floats — row 0 = top, the
    /// exposure applied, a render engine's image as its interface hands it over — and, once the
    /// caller has filled it, the commit. Drawn from the next frame while setTracedShown(true).
    float* beginTracedImage(uint32_t width, uint32_t height);
    void   commitTracedImage();
    /// Whether the frame shows the path-traced picture in place of the rasterized scene (it
    /// does only once there is one: until then, and whenever this is off, the scene is drawn as
    /// its shade mode says). The line overlays and the selection outline are drawn either way.
    void setTracedShown(bool shown) { m_tracedShown = shown; }
    bool tracedShown() const { return m_tracedShown; }
    /// Forgets the picture (leaving the mode, or a picture of a scene that is gone).
    void clearTracedImage();

    // --- THE IMAGE AND THE COLOR BACKDROP (scene/backdroplayer.h, scene/backdropimage.h) -------
    /// The picture behind the scene from now on — the WORKING image (blurred already: see
    /// backdrop::workingImage); null for none. Drawn while the lighting's backdrop mode is Image
    /// (LightingSettings::backdropMode), first in every scene pass but a headset's and a
    /// transparent render's. Waits for the device (the old texture may still be in use).
    void setBackdropImage(const DecodedImagePtr& image);
    /// Whether frames show a backdrop OF THE FRAME now — one drawn behind the scene in every shade
    /// mode and laid under a render (as against the PBR mode's panorama): the mode is Image and
    /// there is a picture, or the mode is Color.
    bool frameBackdropShown() const;

    // --- VR Mode (the OpenXR session lives in src/viewport/vr/; this core sees only Vulkan) -----
    /// Enters VR: builds a second set of scene targets at the headset's per-eye size (@p eyeExtent)
    /// — HDR target, outline mask, post chain — and a composite for the headset's render pass
    /// (@p eyeRenderPass, over its swapchain images; @p encodeSrgb when their format is UNORM so
    /// the composite encodes). Waits for the device. Until endVr(), drawFrame() no longer renders
    /// the desktop camera: it MIRRORS the headset's left eye into the window instead.
    /// @p eyeDepthRenderPass (VK_NULL_HANDLE = none): the session's depth-only pass over its
    /// depth swapchain — the eye target then keeps its depth and resolves it per eye for the
    /// runtime's reprojection (needs MSAA: the resolve shader reads a multisampled image).
    /// @p reducedEffects skips the subsurface blur and bloom in the eyes (a lighter GPU).
    /// @p splatScale sizes the eyes' photo layer — the Gaussian splats — as a share of the eye
    /// (hdrtarget.h: the splats' fill is what a headset frame cannot afford; 1 = the eye's size).
    void beginVr(VkRenderPass eyeRenderPass, VkExtent2D eyeExtent, bool encodeSrgb,
                 VkRenderPass eyeDepthRenderPass = VK_NULL_HANDLE, bool reducedEffects = false,
                 float splatScale = 1.0f);
    /// Leaves VR (waits for the device, frees the eye targets); the desktop view is its own again.
    void endVr();
    /// The eyes' photo layer scale as drawn now (HdrTarget::setPhotoScale: free to change between
    /// frames) — VR Mode's dynamic scale (vulkanwindow_vr.cpp) moves it with the GPU's time.
    void setVrSplatScale(float scale);
    /// Renders one VR frame: the key-light shadow map once, then each eye's scene through its
    /// tracked view (VrEyeView) into the eye targets, composited into @p eyeFramebuffers[eye]
    /// (the headset's framebuffer for the image the caller acquired), and — with a depth pass —
    /// its depth resolved into @p eyeDepthFramebuffers[eye] (null entries skip it). Submits on
    /// the graphics queue — one VR frame in flight: the previous one is waited for first. Throws
    /// VulkanError.
    void drawVrFrame(const VrEyeView views[2], const VkFramebuffer eyeFramebuffers[2],
                     const VkFramebuffer eyeDepthFramebuffers[2] = nullptr);

    // --- GPU timing (POSESTUDIO_GPU_PERF / POSESTUDIO_VR_PERF) ----------------------------------
    /// The GPU time of the last COMPLETED frame of a kind (gpuframetimer.h), read off timestamp
    /// queries where that frame's fence is waited for. Measured whenever the queue has
    /// timestamps: the VR splat scale reads it; the two environment variables only PRINT it.
    using GpuTimings = pose::GpuTimings;
    const GpuTimings& lastGpuTimings() const { return m_gpuTimings; }     ///< the desktop frame's
    const GpuTimings& lastVrGpuTimings() const { return m_vrGpuTimings; } ///< the VR frame's

private:
    void createCommandPool();
    void createCommandBuffers();
    void createSyncObjects();
    void recreateSwapchain();
    /// Records the whole frame graph for one frame — see the file banner and the definition.
    void recordCommandBuffer(VkCommandBuffer cmd, uint32_t imageIndex, VkBuffer captureInto);
    /// The chain of targets one view of the scene is drawn through — a scene target, an outline
    /// mask, the post chain over them and the cartoon lines beside it (vulkanrenderer_detail.h).
    struct SceneTargets;
    /// The view-dependent half of the frame graph (steps 2-5 of recordCommandBuffer: the outline
    /// mask, the HDR scene pass, the photo pass, then the cartoon mode's lines and Glow or the
    /// PBR mode's SSS + bloom) for @p camera into @p targets, writing frame slot @p frameSlot's
    /// UBOs. Shared by the desktop frame, each VR eye and a Cartoon render. Returns whether the
    /// outline mask was drawn (the composite paints no outline otherwise).
    /// @p postEffects off skips the SSS blur and the bloom / Glow (VR Mode's reduced effects);
    /// @p picture: a clean frame of a render — no outline mask, no grid lines (the floor's shadow
    /// alone), no GPU timing; @p clearOverride: the scene pass's clear color in place of the
    /// mode's own (a transparent render draws the scene over black and over white), with every
    /// backdrop left out — the image backdrop and the PBR mode's panorama alike; @p extractBloom
    /// off keeps the bloom / Glow target as an earlier draw left it while the SSS blur still runs
    /// (a transparent render's second draw adds the first draw's bloom: renderCartoonAt).
    bool recordScenePasses(VkCommandBuffer cmd, const Camera& camera, uint32_t frameSlot,
                           const SceneTargets& targets, VkExtent2D extent, bool postEffects = true,
                           bool asyncSplatSort = false, bool picture = false,
                           const glm::vec3* clearOverride = nullptr, bool extractBloom = true);
    /// THE IMAGE OR THE COLOR BACKDROP into the scene pass just begun (first, before anything
    /// else draws): placed for @p extent, adjusted, taken back through the frame's display
    /// transform; @p flat is the frame's clear color, written beside the picture; @p floorShadow
    /// lays the floor's shadow on it (the grid is then not drawn); @p tracedSet lays the Rendered
    /// mode's picture over it in the same draw (backdropimage.frag). Returns whether it drew
    /// (frameBackdropShown, and nothing holds it back: m_backdropHeld).
    bool recordBackdrop(VkCommandBuffer cmd, VkExtent2D extent, const glm::vec3& flat, uint32_t frameSlot,
                        bool floorShadow, VkDescriptorSet tracedSet = VK_NULL_HANDLE);
    /// renderCartoon at one supersampling factor (throws where the device cannot hold it).
    void renderCartoonAt(uint32_t width, uint32_t height, int supersample, bool transparent, bool comparison,
                         const CameraLook* unprocessed, CartoonImage& out);
    /// Whether this frame's composite adds the bloom target, and by how much: the PBR mode's
    /// bloom, or the cartoon renderer's Glow (recordScenePasses rendered it under the same rule).
    bool sceneBloom(bool postEffects, float& strength) const;
    /// Whether the photoreal modes' GLOW passes run for a picture of the look (its bloom, its
    /// halation, or both: PostProcess::recordGlow) — what recordScenePasses, the Rendered mode and
    /// a composite's lookInto all go by.
    bool photoGlow() const;
    /// THE RENDERED MODE's half of the frame graph, in place of recordScenePasses: the outline
    /// mask, then the HDR scene pass holding the path-traced picture and the line overlays over
    /// it, then the photo pass (no shadow map, no meshes, no grid, no subsurface blur, no bloom —
    /// the picture has its own light). Returns whether the outline mask was drawn.
    bool recordTracedPasses(VkCommandBuffer cmd, const Camera& camera, uint32_t frameSlot, VkExtent2D extent);
    /// THE PHOTO PASS (hdrtarget.h) of one scene pass: the Gaussian splats through @p camera into
    /// @p hdr's photo layer, bracketed by the GPU timer's splat stamps — or, with no splat scene,
    /// the pass run empty, which clears the layer (the composite samples it either way).
    void recordPhotoLayer(VkCommandBuffer cmd, const Camera& camera, uint32_t frameSlot, HdrTarget& hdr,
                          bool asyncSplatSort, bool timed = true);

    VulkanContext& m_context;

    std::unique_ptr<ShaderLibrary>   m_shaders; // kept: VR Mode's chain and the offscreen renders' are built later from it

    /// The eye-sized targets + the headset composite of VR Mode (beginVr .. endVr); defined in
    /// vulkanrenderer_detail.h.
    struct VrTargets;
    std::unique_ptr<VrTargets> m_vr;

    std::unique_ptr<VulkanSwapchain> m_swapchain;
    std::unique_ptr<HdrTarget>       m_hdrTarget;   // offscreen HDR scene target (see hdrtarget.h)
    std::unique_ptr<OutlineMask>     m_outlineMask; // the selected model's silhouette coverage (see outlinemask.h)
    std::unique_ptr<PostProcess>     m_postProcess; // SSS + bloom + the tonemapping composite (+ the outline)
    std::unique_ptr<ToonLines>       m_toonLines;   // the cartoon mode's line passes (see toonlines.h)
    std::unique_ptr<Scene>           m_scene; // every scene pass: shadow map, outline mask, the HDR
                                              // scene (backdrop, meshes, overlays) — see scene.h
    std::unique_ptr<Grid>            m_grid;  // floor grid overlay (drawn into the HDR pass after the scene)
    std::unique_ptr<BackdropLayer>   m_backdrop; // the image and the color backdrop (drawn first in the HDR pass)
    bool                             m_backdropHeld = false; // a headset's eyes or a transparent render: no image or color backdrop
    std::unique_ptr<TracedView>      m_traced; // the Rendered mode's picture (tracedview.h)
    bool                             m_tracedShown = false; // see setTracedShown
    float                            m_uiScale = 1.0f; // see setUiScale
    SelectionStyle                   m_selectionStyle;  // see setSelectionStyle
    CameraLook                       m_cameraLook;      // see setCameraLook

    // GPU timestamps (lastGpuTimings): a timer slot per desktop frame in flight and one for the
    // VR frame, each read back after its own fence.
    static constexpr uint32_t kVrTimingSlot = static_cast<uint32_t>(kMaxFramesInFlight);
    GpuFrameTimer   m_timer;
    GpuTimings      m_gpuTimings;
    GpuTimings      m_vrGpuTimings;

    UniqueCommandPool            m_commandPool;
    std::vector<VkCommandBuffer> m_commandBuffers; // one per frame-in-flight; freed with the pool

    // imageAvailable + inFlight are per frame-in-flight; renderFinished is per swapchain
    // image (a semaphore signalled at submit must not be reused until that image's
    // present completes, which is tracked per image, not per frame). RAII owners: destroyed
    // after the destructor body (which has already waited for the device to go idle).
    std::vector<UniqueSemaphore> m_imageAvailableSemaphores;
    std::vector<UniqueSemaphore> m_renderFinishedSemaphores;
    std::vector<UniqueFence>     m_inFlightFences;

    uint32_t   m_currentFrame = 0;
    VkExtent2D m_windowExtent = {0, 0};
    bool       m_framebufferResized = false;
    bool          m_captureRequested = false; ///< See requestCapture().
    CapturedFrame m_capture;                  ///< The last captured frame, until taken.

    Camera m_camera;
};

} // namespace pose

#endif // VULKANRENDERER_H
