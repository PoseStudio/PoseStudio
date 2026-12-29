// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanrenderer_offscreen.cpp
 * @brief VulkanRenderer's OFFSCREEN renders — pictures drawn by the viewport's own passes into
 *        throwaway targets and read back from the GPU: the Gaussian splat layers of a render
 *        (renderSplatLayers) and a Cartoon render (renderCartoon). See vulkanrenderer.h.
 *
 * Both follow one pattern: wait for the device (no frame is in flight while they run, so frame
 * slot 0's camera block, pose buffers and splat order are the picture's for its length), build
 * targets of the picture's own size — every scene pipeline is render-pass-compatible with them,
 * as with VR Mode's — record the frame's passes into ONE blocking submit that ends in a copy to
 * a host buffer, and unpack the half floats on the CPU. Call them on the GUI thread, between
 * frames.
 */

#include "vulkanrenderer.h"

#include "vulkanrenderer_detail.h"
#include "scene/colorlut.h" // ColorLut (the color grading table the post chain is handed)

#include "attachmentimage.h"
#include "renderpassbuilder.h"
#include "vulkanbuffer.h"
#include "vulkancommands.h"

#include "colorcurves.h"
#include "envlever.h"
#include "parallelfor.h"

#include "scene.h"
#include "shademode.h"
#include "toonsettings.h"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace pose {

using namespace rendererdetail;

namespace {

/// The image a Cartoon render's composite draws into and a copy then reads back — the picture's
/// stand-in for the swapchain image: one linear RGBA16F attachment, overwritten (DONT_CARE) and
/// left a copy SOURCE, with the pass and the framebuffer that draw into it. Members in reverse
/// destruction order.
struct PictureTarget {
    UniqueRenderPass  pass;
    AttachmentImage   image;
    UniqueFramebuffer framebuffer;
};

PictureTarget makePictureTarget(VulkanContext& context, VkExtent2D extent) {
    const VkDevice device = context.device();
    PictureTarget  picture;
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
    picture.pass = RenderPassBuilder()
                       .color(HdrTarget::kColorFormat, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                              VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL)
                       .dependencies(deps)
                       .build(device);
    picture.image = AttachmentImage(context, HdrTarget::kColorFormat, extent, VK_SAMPLE_COUNT_1_BIT,
                                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                                    VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageView view = picture.image.view();
    picture.framebuffer = createFramebuffer(device, picture.pass.get(), &view, 1, extent);
    return picture;
}

/// A Cartoon render's read-back, AVERAGED DOWN into the picture: @p overBlack is the scene as
/// drawn — half-float RGBA, @p width × @p factor by @p height × @p factor, top row first — and
/// each pixel of @p rgba (resized here: @p width × @p height RGBA floats) the mean of its
/// @p factor × @p factor block of samples, in linear light; the rows across the cores.
/// @p overWhite, when given, is the same scene drawn over a WHITE backdrop where @p overBlack
/// was drawn over black: what the two differ by is how much of the backdrop shows through, so
/// alpha = 1 − the mean difference, and the color (over black) is already premultiplied by it.
/// Without it alpha is 1.
void averageDown(const uint16_t* overBlack, const uint16_t* overWhite, uint32_t width, uint32_t height,
                 uint32_t factor, std::vector<float>& rgba) {
    rgba.assign(static_cast<std::size_t>(width) * height * 4u, 0.0f);
    const float       share = 1.0f / static_cast<float>(factor * factor);
    const std::size_t stride = static_cast<std::size_t>(width * factor) * 4u; // (the drawn picture's row)
    parallelFor(static_cast<int>(height), [&](int y) {
        float* row = rgba.data() + static_cast<std::size_t>(y) * width * 4u;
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

/// POSESTUDIO_CARTOON_NO_COMPARE=1: a Cartoon render draws no comparison (the Render window's
/// Compare stays greyed for it) — the A/B of the second draw's cost.
const bool kNoCartoonComparison = envSet("POSESTUDIO_CARTOON_NO_COMPARE");

/// The PBR backdrop a TRANSPARENT comparison's second draw is made over (linear, before the
/// tonemap): grey enough that the ACES fit shows it well below its shoulder (0.62), where the fit
/// is taken back exactly in half floats.
constexpr float kComparisonBackdrop = 0.5f;

/// A transparent COMPARISON's read-back (renderCartoonAt), averaged down as averageDown does — but
/// the PBR mode's composite ENDS IN THE ACES FIT (@p aces; a clamp to 0..1 without it), which is
/// not linear in the backdrop, so the difference of the two draws is no coverage as it stands.
/// Each SAMPLE is first taken back through the fit (colorcurves::tonemapAcesInverse; the fit is
/// one-to-one below white, and what it shows as white comes back as the light that just reaches
/// white): over black that is the scene's own light × its coverage, over the grey
/// kComparisonBackdrop that plus (1 − coverage) × the grey. So alpha = 1 − (the difference / the
/// grey), and the color over black is the scene's LINEAR light premultiplied by it — what a
/// transparent engine render hands the Render window (shown through the fit there: no
/// tonemap twice, an exact edge).
void averageDownUntoned(const uint16_t* overBlack, const uint16_t* overGrey, uint32_t width, uint32_t height,
                        uint32_t factor, bool aces, std::vector<float>& rgba) {
    rgba.assign(static_cast<std::size_t>(width) * height * 4u, 0.0f);
    const float       share = 1.0f / static_cast<float>(factor * factor);
    const std::size_t stride = static_cast<std::size_t>(width * factor) * 4u;
    const auto        untone = [aces](uint16_t half) {
        const float shown = std::clamp(glm::unpackHalf1x16(half), 0.0f, 1.0f);
        return aces ? colorcurves::tonemapAcesInverse(shown) : shown;
    };
    parallelFor(static_cast<int>(height), [&](int y) {
        float* row = rgba.data() + static_cast<std::size_t>(y) * width * 4u;
        for (uint32_t x = 0; x < width; ++x) {
            float sum[3] = {0.0f, 0.0f, 0.0f};
            float covered = 0.0f;
            for (uint32_t sy = 0; sy < factor; ++sy) {
                const std::size_t at = (static_cast<std::size_t>(y) * factor + sy) * stride +
                                       static_cast<std::size_t>(x) * factor * 4u;
                for (uint32_t sx = 0; sx < factor; ++sx) {
                    const uint16_t* p = overBlack + at + static_cast<std::size_t>(sx) * 4u;
                    const uint16_t* q = overGrey + at + static_cast<std::size_t>(sx) * 4u;
                    float           through = 0.0f;
                    for (int c = 0; c < 3; ++c) {
                        const float own = untone(p[c]);
                        sum[c] += own;
                        through += (untone(q[c]) - own) / 3.0f;
                    }
                    covered += std::clamp(1.0f - through / kComparisonBackdrop, 0.0f, 1.0f);
                }
            }
            const float alpha = covered * share;
            for (int c = 0; c < 3; ++c) {
                row[x * 4u + c] = sum[c] * share; // (premultiplied: the light over black)
            }
            row[x * 4u + 3] = alpha;
        }
    });
}

} // namespace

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
    VulkanBuffer       allBuffer = makeReadbackBuffer(m_context, bytes);
    VulkanBuffer       frontBuffer = makeReadbackBuffer(m_context, bytes);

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

bool VulkanRenderer::renderCartoon(uint32_t width, uint32_t height, int supersample, bool transparent, CartoonImage& out,
                                   bool comparison, const CameraLook* look, const CameraLook* unprocessed) {
    if (width == 0 || height == 0) {
        return false;
    }
    // No frame is in flight while this runs: frame slot 0's camera block and pose buffers are this
    // picture's for its length, and the next frame writes its own again.
    vkDeviceWaitIdle(m_context.device());

    // THE PICTURE'S LOOK: a render's where it is given (the post processing is part of a render's
    // picture and no part of the viewport's), the viewport's put back afterwards. Only the member
    // is swapped: the viewport's post chain keeps its own color LUT (the picture's chain is
    // handed the picture's, renderCartoonAt).
    struct LookState {
        CameraLook& member;
        CameraLook  kept;
        ~LookState() { member = std::move(kept); }
    } keepLook{m_cameraLook, m_cameraLook};
    if (look != nullptr) {
        m_cameraLook = *look;
    }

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
            renderCartoonAt(width, height, factor, transparent, comparison, unprocessed, out);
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
                                     bool comparison, const CameraLook* unprocessed, CartoonImage& out) {
    const uint32_t   slot = 0;
    const uint32_t   factor = static_cast<uint32_t>(supersample);
    const VkExtent2D extent{width * factor, height * factor};
    ShaderLibrary&   shaders = *m_shaders;

    // 1. THE PICTURE'S OWN TARGETS, for this render alone: the scene targets every scene pipeline
    // is render-pass-compatible with (as VR Mode's and the splat layers' are), the image the
    // composite draws into — where the viewport composites into its swapchain — and a post chain
    // and line passes over them.
    // (The outline mask is the viewport's: a valid image the composite never reads here — a
    // picture has no selection outline.)
    HdrTarget     target(m_context, extent, shaders.get("fullscreen.vert"), shaders.get("photoresolve.frag"), 1.0f);
    PictureTarget picture = makePictureTarget(m_context, extent);
    PostProcess   post(m_context, picture.pass.get(), postSources(target, *m_outlineMask), extent, postShaders(shaders));
    ToonLines     toon(m_context, post.targetPass(), toonSources(target, post), extent, toonShaders(shaders, m_context));
    if (m_cameraLook.lut != nullptr) {
        post.setLut(m_cameraLook.lut->rgb.data(), m_cameraLook.lut->size); // the look's color LUT, for this chain
    }

    // The viewport's view through the picture's shape (the camera's height is the render's).
    Camera camera = m_camera;
    camera.setViewportSize(static_cast<float>(extent.width), static_cast<float>(extent.height));

    const VkDeviceSize bytes = static_cast<VkDeviceSize>(extent.width) * extent.height * 4u * sizeof(uint16_t);
    // A TRANSPARENT picture is the scene drawn twice, over black and over white: what the two
    // differ by is what of the backdrop shows through — exactly, for every kind of drawing there
    // is (an antialiased edge, a line, the floor's shadow, glass, a blended lash) that is LINEAR
    // in the backdrop. THE GLOW IS NOT: the bloom's bright-extract knows no "backdrop", so a white
    // one blooms (it is over the threshold) where a black one does not, and its blur reaches into
    // the figure's silhouette — which the difference then counted as backdrop showing through
    // her (measured on a 1024-pixel picture of a standing figure, until 2026-12-01: at a Glow of
    // 100 % the two pixels inside every outline read an alpha of 0.94 on average and 0.81 at the
    // least, at 25 % 0.99 and 0.95 — a band about four pixels deep, so whatever is thinner than
    // that is opaque nowhere). So the glow is extracted ONCE, from the draw over black — the
    // figure's own glow, with no backdrop in it — and the draw over white adds that same bloom
    // target: the two pictures differ by the backdrop alone again.
    VulkanBuffer first = makeReadbackBuffer(m_context, bytes);
    VulkanBuffer second;
    if (transparent) {
        second = makeReadbackBuffer(m_context, bytes);
    }

    // 2. THE DRAWS: the frame's own passes into those targets, composited into the picture and
    // copied out — once, or once per backdrop — in the scene's shade mode as it stands (the
    // cartoon mode first, then the PBR Shaded mode for the comparison). @p extractBloom: this draw
    // renders the bloom chain's targets; without it the composite adds what the draw before it
    // left in them — nothing writes the bloom target in between — while the PBR mode's SSS blur
    // still runs (it is in the light both draws must agree on).
    const auto draws = [&](bool tonemap, const glm::vec3* firstBackdrop, const glm::vec3* secondBackdrop) {
        submitImmediate(m_context, [&](VkCommandBuffer cmd) {
            m_scene->recordShadowPass(cmd, slot);
            const auto draw = [&](const glm::vec3* backdrop, VkBuffer into, bool extractBloom) {
                recordScenePasses(cmd, camera, slot, SceneTargets{target, *m_outlineMask, post, toon}, extent,
                                  /*postEffects=*/true, /*asyncSplatSort=*/false, /*picture=*/true, backdrop, extractBloom);
                VkRenderPassBeginInfo pass{};
                pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
                pass.renderPass = picture.pass.get();
                pass.framebuffer = picture.framebuffer.get();
                pass.renderArea.extent = extent;
                vkCmdBeginRenderPass(cmd, &pass, VK_SUBPASS_CONTENTS_INLINE);
                setFullViewport(cmd, extent);
                PostProcess::CompositeOptions options; // (no sRGB encode: the picture is read back linear)
                target.photoUvScale(options.photoUvScale);
                options.edgeMode = kSplatEdgeBlend ? target.coverageMode() : 0;
                // The picture wears the look: the camera's white balance and the post
                // processing's lens effects. (A transparent picture's coverage is the difference
                // of two draws, so only what is linear in the backdrop is in them; the rest goes
                // on the finished picture, below — as the film grain always does: drawn into the
                // supersampled picture its grains would be averaged away.)
                lookInto(options, transparent ? lookBeforeMatte(m_cameraLook) : lookWithoutGrain(m_cameraLook),
                         photoGlow(), m_cameraLook.details());
                const bool bloom = sceneBloom(true, options.bloomStrength);
                post.recordComposite(cmd, tonemap, bloom, /*outlineWidthPx=*/0.0f, options);
                vkCmdEndRenderPass(cmd);
                VkBufferImageCopy region{};
                region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                region.imageExtent = {extent.width, extent.height, 1};
                vkCmdCopyImageToBuffer(cmd, picture.image.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, into, 1, &region);
            };
            draw(firstBackdrop, first.handle(), /*extractBloom=*/true);
            if (transparent) {
                draw(secondBackdrop, second.handle(), /*extractBloom=*/false);
            }
        });
    };
    const auto readBack = [&](const uint16_t*& overFirst, const uint16_t*& overSecond) {
        overFirst = static_cast<const uint16_t*>(first.mappedData());
        overSecond = transparent ? static_cast<const uint16_t*>(second.mappedData()) : nullptr;
        if (overFirst == nullptr || (transparent && overSecond == nullptr)) {
            throw VulkanError("The picture could not be read back from the graphics device.");
        }
    };
    const glm::vec3 black(0.0f);
    const glm::vec3 white(1.0f);

    // 3. THE PICTURE (the cartoon mode: no tonemap, its colors are the colors shown), and THE
    // AVERAGE: the samples of each pixel's block, in linear light.
    draws(/*tonemap=*/false, transparent ? &black : nullptr, &white);
    const uint16_t* overBlack = nullptr;
    const uint16_t* overWhite = nullptr;
    readBack(overBlack, overWhite);
    out.width = width;
    out.height = height;
    out.supersample = supersample;
    averageDown(overBlack, overWhite, width, height, factor, out.rgba);
    // The rest of the look on the finished picture (cameralook.h): the film grain, and on a
    // transparent picture everything lookAfterMatte names, with a fisheye's surround as nothing
    // rather than black.
    // (@p tonemapped: the picture holds the scene's light and is shown through the tone map — the
    // transparent comparison's; every other picture here holds the colors shown.)
    const auto finishLook = [&](std::vector<float>& rgba, bool tonemapped) {
        if (rgba.empty()) {
            return;
        }
        applyCameraLook(rgba.data(), static_cast<int>(width), static_cast<int>(height),
                        transparent ? lookAfterMatte(m_cameraLook) : lookGrainAlone(m_cameraLook), /*bendFisheye=*/true,
                        /*bloom=*/nullptr, tonemapped);
        if (transparent) {
            clearLensSurround(rgba.data(), static_cast<int>(width), static_cast<int>(height), m_cameraLook, static_cast<int>(factor));
        }
    };
    finishLook(out.rgba, /*tonemapped=*/false);

    // 3b. THE PICTURE BEFORE POST PROCESSING (the Render window's Compare on its Post Processing
    // tab): the same draws through @p unprocessed — the camera's white balance and fisheye, the
    // post processing switched off — in the cartoon mode still, before the comparison changes it.
    // The picture's chain keeps the look's color LUT: the unprocessed look has none, so the
    // composite reads it at a strength of 0. A picture the device cannot draw costs the render
    // nothing: it stands, with no such picture.
    out.unprocessed.clear();
    if (unprocessed != nullptr) {
        CameraLook rendered = m_cameraLook;
        m_cameraLook = *unprocessed;
        try {
            draws(/*tonemap=*/false, transparent ? &black : nullptr, &white);
            readBack(overBlack, overWhite);
            averageDown(overBlack, overWhite, width, height, factor, out.unprocessed);
            finishLook(out.unprocessed, /*tonemapped=*/false);
        } catch (const VulkanError&) {
            vkDeviceWaitIdle(m_context.device());
            out.unprocessed.clear();
        }
        m_cameraLook = std::move(rendered);
    }

    // 4. THE COMPARISON (the Render window's Compare): the same view, targets and supersampling,
    // in the PBR Shaded mode — the viewport's photoreal picture of what was cartooned. In a submit
    // of its own: the camera block of frame slot 0 is written as a draw is RECORDED, and the
    // cartoon mode's would be the PBR mode's by the time the first submit ran. Opaque, it is the
    // composite's own output, ACES and all, exactly as the viewport shows it; transparent, it is
    // drawn over black and a grey and the tonemap taken back out (averageDownUntoned).
    out.comparison.clear();
    out.comparisonTonemap = false;
    // A comparison the device cannot draw costs the render nothing: the picture stands, with none.
    if (comparison && !kNoCartoonComparison) {
        const bool aces = m_scene->lightingSettings().tonemap;
        m_scene->setShadeMode(kDefaultShadeMode);
        try {
            const glm::vec3 grey(kComparisonBackdrop);
            draws(/*tonemap=*/aces, transparent ? &black : nullptr, &grey);
            readBack(overBlack, overWhite);
            if (transparent) {
                averageDownUntoned(overBlack, overWhite, width, height, factor, aces, out.comparison);
                out.comparisonTonemap = aces;
                finishLook(out.comparison, /*tonemapped=*/aces);
            } else {
                averageDown(overBlack, nullptr, width, height, factor, out.comparison);
                finishLook(out.comparison, /*tonemapped=*/false);
            }
        } catch (const VulkanError&) {
            vkDeviceWaitIdle(m_context.device());
            out.comparison.clear();
            out.comparisonTonemap = false;
        }
        m_scene->setShadeMode(cartoonShadeMode()); // (renderCartoon puts the viewport's own back)
    }
}

} // namespace pose
