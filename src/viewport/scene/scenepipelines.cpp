// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file scenepipelines.cpp
 * @brief Construction of the scene's layouts, sets, fallbacks, and mesh pipelines. See
 *        scenepipelines.h.
 */

#include "scenepipelines.h"

#include "cameraubo.h" // sizeof(CameraUbo)
#include "descriptorutil.h"
#include "iblmaps.h"
#include "mesh.h" // MeshPushConstants
#include "shadowmap.h"
#include "splatcloud.h" // SplatPushConstants
#include "vertexlayout.h" // how a pipeline reads a Vertex: its vertex-input binding and attributes
#include "vulkancommon.h" // kMaxFramesInFlight
#include "vulkancontext.h"
#include "vulkanimage.h"
#include "vulkanpipeline.h"

#include <array>

namespace pose {

PipelineConfig ScenePipelines::meshConfig() const {
    // set 0 = camera, set 1 = material textures, set 2 = per-model pose data + materials,
    // set 3 = IBL maps (prefiltered specular cubemap + BRDF LUT) + the shadow map.
    const VkVertexInputBindingDescription binding = vertexBindingDescription();
    const auto                            attrs = vertexAttributeDescriptions();
    PipelineConfig config;
    config.pushConstantSize = sizeof(MeshPushConstants);
    config.pushConstantStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    config.depthTestEnable = true;
    config.depthWriteEnable = true;
    config.blendEnable = false;
    // The HDR pass has a second color attachment: the SPECULAR target the SSS blur must not
    // smear. The opaque pipeline writes it (mesh.frag routes the PBR specular there), the
    // variants that lay a layer over the frame BLEND over it (blendColorAttachment1), every other
    // variant masks it off.
    config.colorAttachmentCount = 2;
    config.writeColorAttachment1 = false;
    // No back-face culling (PipelineConfig's default): imported OBJ winding is inconsistent in
    // the wild, so we'd risk an invisible/inside-out model. The fragment shader instead flips the
    // normal per gl_FrontFacing for correct two-sided lighting. Revisit once we normalize winding
    // on import.
    config.vertexBindings.assign(1, binding);
    config.vertexAttributes.assign(attrs.begin(), attrs.end());
    config.descriptorSetLayouts = {m_cameraSetLayout.get(), m_materialSetLayout.get(), m_poseSetLayout.get(),
                                   m_iblSetLayout.get()};
    return config;
}

ScenePipelines::ScenePipelines(VulkanContext& context, VkRenderPass renderPass, VkRenderPass photoRenderPass,
                               const std::vector<char>& vertSpirv,
                               const std::vector<char>& fragSpirv,
                               const std::vector<char>& backgroundVertSpirv,
                               const std::vector<char>& backgroundFragSpirv,
                               const std::vector<char>& splatVertSpirv,
                               const std::vector<char>& splatFragSpirv)
    : m_device(context.device()) {
    // --- Layouts (see the member comments for what each set carries) ---
    m_cameraSetLayout = createDescriptorSetLayout(
        m_device, {descriptorBinding(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)});
    // Set 1: the mesh's texture maps (mesh.h's MaterialBinding, eleven: diffuse, detail
    // normal/bump, the parameter map, spec mask, translucency, pore normal, a bump beside a
    // normal, emission, the layer map, the sheen color, the cartoon map).
    m_materialSetLayout = createDescriptorSetLayout(
        m_device, uniformBindings(kMaterialBindingCount, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                  VK_SHADER_STAGE_FRAGMENT_BIT));
    // Set 2: the per-model pose data (joints, corrective weights, corrective deltas) and, since
    // 2026-11-09, the MATERIAL BUFFER (binding 3 — read by the fragment stage, and by the vertex
    // stage for the UV transform) and, since 2026-12-05, the DENT's values (binding 4: a limb
    // pressing a breast, breastdent.h — read by the vertex stage's corrective blend).
    m_poseSetLayout = createDescriptorSetLayout(
        m_device, uniformBindings(5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                  VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT));
    m_iblSetLayout = createDescriptorSetLayout(
        m_device, uniformBindings(4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                  VK_SHADER_STAGE_FRAGMENT_BIT));
    m_splatSetLayout = createDescriptorSetLayout(
        m_device, uniformBindings(3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_SHADER_STAGE_VERTEX_BIT));

    // --- The scene-wide IBL/shadow set: one static set, its bindings written by
    // writeShadowMap (once) and writeEnvironment (per environment). ---
    m_iblPool = createDescriptorPool(m_device, {poolSize(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4)}, 1);
    m_iblSet = allocateDescriptorSet(m_device, m_iblPool.get(), m_iblSetLayout.get());

    // --- The per-frame camera UBO sets ---
    m_cameraPool = createDescriptorPool(
        m_device, {poolSize(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kMaxFramesInFlight)}, kMaxFramesInFlight);
    m_cameraSets.resize(kMaxFramesInFlight);
    allocateDescriptorSets(m_device, m_cameraPool.get(), m_cameraSetLayout.get(), kMaxFramesInFlight,
                           m_cameraSets.data());
    m_cameraBuffers.reserve(kMaxFramesInFlight);
    for (int i = 0; i < kMaxFramesInFlight; ++i) {
        m_cameraBuffers.emplace_back(createMappedUniformBuffer(context, sizeof(CameraUbo)));
        const VkDescriptorBufferInfo info = bufferInfo(m_cameraBuffers[i].handle(), sizeof(CameraUbo));
        writeBufferDescriptors(m_device, m_cameraSets[i], 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &info, 1);
    }

    // --- Fallback textures ---
    // 1x1 opaque-white fallback texture so untextured meshes can share the same pipeline/shader:
    // sampling white and multiplying by baseColor just yields baseColor.
    const uint8_t white[4] = {255, 255, 255, 255};
    m_fallbackDiffuse = std::make_unique<VulkanTexture>(context, white, 1, 1);
    // 1x1 flat-normal fallback (tangent-space +Z, i.e. no perturbation) for meshes with no detail
    // map. Linear, not sRGB — normal/bump data must be sampled verbatim.
    const uint8_t flatNormal[4] = {128, 128, 255, 255};
    m_fallbackNormal = std::make_unique<VulkanTexture>(context, flatNormal, 1, 1, /*srgb=*/false);

    // --- The mesh pipelines: one shader pair, one layout set, several fixed-function variants,
    // each a fresh meshConfig() with only its own deltas set ---

    // Opaque: writes the specular attachment plainly (see meshConfig).
    {
        PipelineConfig config = meshConfig();
        config.writeColorAttachment1 = true;
        m_opaque = std::make_unique<VulkanPipeline>(context, renderPass, vertSpirv, fragSpirv, config);
    }

    // Transparent variant for see-through material zones (eye moisture, cornea, later hair/lashes):
    // alpha-blend over what's already there, and keep depth *testing* (so opaque geometry in front
    // still occludes) but disable depth *writes* (so overlapping transparent layers don't reject
    // each other and nothing behind the mostly-clear surface gets occluded). Drawn after the opaque
    // pass. Same shaders/layout — only the blend + depth-write state differs.
    {
        PipelineConfig config = meshConfig();
        config.blendEnable = true;
        config.depthWriteEnable = false;
        config.colorWriteAlpha = false; // don't clobber the SSS mask under blended shells/cards
        // ... and laid over the SPECULAR target as over the color (2026-12-18): mesh.frag routes the
        // layer's own specular there with its alpha, so the specular of what lies beneath is covered
        // by the share the layer covers. (Masked, as it was, that specular came back at full
        // strength over the layer, and the layer's own glints were blurred by the SSS of the skin
        // beneath.)
        config.blendColorAttachment1 = true;
        m_transparent =
            std::make_unique<VulkanPipeline>(context, renderPass, vertSpirv, fragSpirv, config);
    }

    // TRANSMISSION (2026-11-10): a transmissive zone — glass, water, a gem — is drawn TWICE in the
    // transparent pass with these two variants: the first MULTIPLIES the frame behind it by what
    // the surface lets through (ZERO / SRC_COLOR: out = dst × src, a per-channel tint), the
    // second ADDS its own reflection and what is left of its diffuse (ONE / ONE). Two draws make
    // a per-channel transmittance without dual-source blending, which not every device has.
    // Depth test on, write off, alpha masked, and the specular target blended by the same factors,
    // as the transparent variant's: the first draw multiplies the specular behind the surface by
    // what it lets through, the second adds its own. The shader tells the draws apart by their
    // kinds (MeshDrawKind::TransmitMultiply / TransmitAdd); Scene::record binds each in turn.
    for (int pass = 0; pass < 2; ++pass) {
        PipelineConfig config = meshConfig();
        config.blendEnable = true;
        config.depthWriteEnable = false;
        config.colorWriteAlpha = false;
        config.srcColorBlendFactor = pass == 0 ? VK_BLEND_FACTOR_ZERO : VK_BLEND_FACTOR_ONE;
        config.dstColorBlendFactor = pass == 0 ? VK_BLEND_FACTOR_SRC_COLOR : VK_BLEND_FACTOR_ONE;
        config.blendColorAttachment1 = true;
        (pass == 0 ? m_transmitMultiply : m_transmitAdd) =
            std::make_unique<VulkanPipeline>(context, renderPass, vertSpirv, fragSpirv, config);
    }

    // Wireframe (the wireframe shade modes): the same shaders and layout rasterized as triangle
    // EDGES (LINE polygon mode), depth-tested and written, pulled a hair toward the camera by a
    // negative depth bias so a surface's own edges win over its coplanar fill in the overlay
    // modes. Alpha and the specular attachment are masked — a wire is neither skin nor a glint.
    // Skipped on a device without fillModeNonSolid; the wire modes then show their surface alone
    // (a Clay surface where the row has none — see Scene::record).
    if (context.supportsWireframe()) {
        PipelineConfig config = meshConfig();
        config.colorWriteAlpha = false;
        config.polygonMode = VK_POLYGON_MODE_LINE;
        config.depthBiasConstant = -1.0f;
        config.depthBiasSlope = -1.0f;
        m_wire = std::make_unique<VulkanPipeline>(context, renderPass, vertSpirv, fragSpirv, config);
    }

    // Hidden-line surface fill: depth test + write with EVERY color write masked, so the
    // surface occludes the grid and the wires behind it while the framebuffer keeps the viewport's
    // clear color — the classic hidden-line drawing once the wire pass draws over it.
    {
        PipelineConfig config = meshConfig();
        config.colorWriteRgb = false;
        config.colorWriteAlpha = false;
        m_hiddenLine =
            std::make_unique<VulkanPipeline>(context, renderPass, vertSpirv, fragSpirv, config);
    }

    // HDRI backdrop: a fullscreen triangle sampling the environment cube along the eye ray, drawn
    // FIRST in the main pass with depth test/write off so everything else renders over it. Its own
    // two-set layout: 0 = camera UBO, 1 = the scene-wide IBL/shadow set (it samples binding 0).
    {
        PipelineConfig config;
        config.depthTestEnable = false;
        config.depthWriteEnable = false;
        config.blendEnable = false;
        config.colorAttachmentCount = 2; // the spec target is present but masked off (writeColorAttachment1 false)
        config.descriptorSetLayouts = {m_cameraSetLayout.get(), m_iblSetLayout.get()};
        m_background = std::make_unique<VulkanPipeline>(context, renderPass, backgroundVertSpirv,
                                                        backgroundFragSpirv, config);
    }

    // GAUSSIAN SPLATS (splatcloud.h): a four-vertex triangle strip instanced once a splat (no
    // vertex buffer; gl_InstanceIndex is the sorted slot), blended far-first into the PHOTO PASS
    // (hdrtarget.h: the layer, single-sample, over the resolved scene depth) — depth-tested
    // against the opaque geometry, never written (a translucent cloud must not occlude) — IN THE
    // TRAINERS' OWN COLOR SPACE: a splat's color as the file has it, display-referred,
    // accumulated premultiplied with its coverage (the standard "over" blend), which the
    // composite lays over the tonemapped scene. The first cut blended the splats into the HDR
    // color itself through the inverse tonemap, and the convex inverse weighed every bright
    // splat more than it was trained to: skin read as speckled, oily and sparkling, a sunlit
    // scene blew out; the second drew the layer as a third attachment of the scene pass, at its
    // MSAA, and four blends a pixel of every quad were the whole of a frame's GPU time (nothing
    // of the splats touches the HDR color, the SSS mask or the specular either way; a figure
    // standing inside a capture is shaded as ever and covered by the composite). Its own two-set
    // layout: 0 = camera UBO, 1 = the cloud's buffers; the push block is splat.vert's.
    {
        PipelineConfig config;
        config.pushConstantSize = sizeof(SplatPushConstants);
        config.pushConstantStages = VK_SHADER_STAGE_VERTEX_BIT;
        config.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        config.blendEnable = true;
        config.depthTestEnable = true;
        config.depthWriteEnable = false;
        config.singleSample = true;
        config.colorAttachmentCount = 1;
        config.descriptorSetLayouts = {m_cameraSetLayout.get(), m_splatSetLayout.get()};
        m_splat = std::make_unique<VulkanPipeline>(context, photoRenderPass, splatVertSpirv, splatFragSpirv, config);
    }
}

void ScenePipelines::buildDepthCutout(VulkanContext& context, VkRenderPass renderPass, const std::vector<char>& vertSpirv,
                                      const std::vector<char>& fragSpirv) {
    // The hidden-line fill's fixed-function state — depth test and write, every color write
    // masked — over the mesh pipelines' own layout, with the cutout's fragment stage.
    PipelineConfig config = meshConfig();
    config.colorWriteRgb = false;
    config.colorWriteAlpha = false;
    m_depthCutout = std::make_unique<VulkanPipeline>(context, renderPass, vertSpirv, fragSpirv, config);
}

void ScenePipelines::buildOutlineCutout(VulkanContext& context, VkRenderPass maskPass, const std::vector<char>& vertSpirv,
                                        const std::vector<char>& fragSpirv) {
    // The mask pass's state — one coverage attachment written outright, no depth (the mask is the
    // object's whole silhouette, occluded or not) — over the mesh pipelines' layout, so a card is
    // drawn by Mesh::record with its own map and material entry bound.
    PipelineConfig config = meshConfig();
    config.colorAttachmentCount = 1;
    config.depthTestEnable = false;
    config.depthWriteEnable = false;
    config.blendEnable = false;
    m_outlineCutout = std::make_unique<VulkanPipeline>(context, maskPass, vertSpirv, fragSpirv, config);
}

void ScenePipelines::buildShadowCutout(VulkanContext& context, VkRenderPass shadowPass, const std::vector<char>& vertSpirv,
                                       const std::vector<char>& fragSpirv, float depthBiasConstant,
                                       float depthBiasSlope) {
    // The shadow pass's state — its single-sample depth-only pass, depth test and write, the
    // static bias against acne — over the mesh pipelines' layout, so a card is drawn by
    // Mesh::record with its own map (set 1) and its pose and material entry (set 2) bound.
    PipelineConfig config = meshConfig();
    config.singleSample = true;
    config.hasColorAttachment = false;
    config.depthBiasConstant = depthBiasConstant;
    config.depthBiasSlope = depthBiasSlope;
    m_shadowCutout = std::make_unique<VulkanPipeline>(context, shadowPass, vertSpirv, fragSpirv, config);
}

void ScenePipelines::buildCardCutout(VulkanContext& context, VkRenderPass renderPass, const std::vector<char>& vertSpirv,
                                     const std::vector<char>& fragSpirv) {
    // The opaque variant's state — depth test and write, no blending, the second attachment
    // written (the PBR mode's specular, kept out of the SSS blur; the cartoon mode's record: a
    // cut card takes lines like any surface).
    PipelineConfig config = meshConfig();
    config.writeColorAttachment1 = true;
    m_cardCutout = std::make_unique<VulkanPipeline>(context, renderPass, vertSpirv, fragSpirv, config);
    // ... and the FRINGE: the transparent variant's state over the same shaders.
    PipelineConfig fringe = meshConfig();
    fringe.blendEnable = true;
    fringe.depthWriteEnable = false;
    fringe.colorWriteAlpha = false; // (the SSS mask: the cut wrote 0 there)
    fringe.blendColorAttachment1 = true; // (over the specular beneath too: the transparent variant's rule)
    m_cardFringe = std::make_unique<VulkanPipeline>(context, renderPass, vertSpirv, fragSpirv, fringe);
}

ScenePipelines::~ScenePipelines() = default;

void ScenePipelines::writeShadowMap(const ShadowMap& shadowMap) {
    // Bindings 2 + 3 = the shadow map (comparison + raw-depth samplers), written once
    // (writeEnvironment rewrites only 0/1).
    const VkDescriptorImageInfo infos[2] = {shadowMap.descriptorInfo(), shadowMap.rawDescriptorInfo()};
    writeCombinedImageSamplers(m_device, m_iblSet, 2, infos, 2);
}

void ScenePipelines::writeEnvironment(const IblMaps& maps) {
    const VkDescriptorImageInfo infos[2] = {maps.specularInfo(), maps.brdfInfo()};
    writeCombinedImageSamplers(m_device, m_iblSet, 0, infos, 2);
}

} // namespace pose
