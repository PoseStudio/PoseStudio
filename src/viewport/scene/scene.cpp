// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file scene.cpp
 * @brief Scene construction/teardown, the environment upload, the models, the light objects and
 *        what is selected, the per-frame record sequence (shadow, outline, scene, overlays,
 *        splats), and the active-figure logic. See scene.h.
 *
 * The first of Scene's four translation units, and the only one that records commands: the CPU
 * picking is scenepicking.cpp's, the posing forwarders sceneposing.cpp's, the Materials tab's
 * side scenematerials.cpp's.
 */

#include "scene.h"

#include "camera.h"
#include "cameraubo.h"
#include "envlever.h" // envSet: POSESTUDIO_CARDS_BLENDED
#include "iblmaps.h"
#include "lineoverlay.h"
#include "model.h"
#include "modeldata.h"
#include "outlinepass.h"
#include "scenepipelines.h"
#include "shadowmap.h" // the shadow map's render pass, which the card pipeline builds against
#include "shadowpass.h"
#include "splatcloud.h"
#include "vulkancontext.h"
#include "vulkanpipeline.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <vector>

namespace pose {

Scene::Scene(VulkanContext& context, VkRenderPass renderPass, VkRenderPass outlineMaskPass, VkRenderPass photoPass,
             const std::vector<char>& vertSpirv, const std::vector<char>& fragSpirv,
             const std::vector<char>& skeletonVertSpirv, const std::vector<char>& skeletonFragSpirv,
             const std::vector<char>& shadowVertSpirv, const std::vector<char>& shadowFragSpirv,
             const std::vector<char>& backgroundVertSpirv,
             const std::vector<char>& backgroundFragSpirv,
             const std::vector<char>& outlineMaskFragSpirv,
             const std::vector<char>& splatVertSpirv, const std::vector<char>& splatFragSpirv,
             const std::vector<char>& splatMaskFragSpirv)
    : m_context(context) {
    // The shared plumbing first: every pass below builds against its layouts.
    m_pipelines = std::make_unique<ScenePipelines>(m_context, renderPass, photoPass, vertSpirv, fragSpirv,
                                                   backgroundVertSpirv, backgroundFragSpirv,
                                                   splatVertSpirv, splatFragSpirv);

    // The shadow pass (map + pipeline) needs the pose set layout; the scene-wide set 3 needs the
    // map — so the pass is built right after the layouts and its map written into set 3 next,
    // all before the first frame can sample it.
    m_shadowPass = std::make_unique<ShadowPass>(m_context, m_pipelines->poseSetLayout(),
                                                shadowVertSpirv, shadowFragSpirv);
    m_pipelines->writeShadowMap(m_shadowPass->shadowMap());

    // The selection-outline mask pass (shadow.vert again, projected by the camera) and the line
    // overlay (skeleton, pin markers, the orthographic floor line).
    m_outlinePass = std::make_unique<OutlinePass>(m_context, outlineMaskPass,
                                                  m_pipelines->poseSetLayout(), shadowVertSpirv,
                                                  outlineMaskFragSpirv, m_pipelines->cameraSetLayout(),
                                                  m_pipelines->splatSetLayout(), splatVertSpirv,
                                                  splatMaskFragSpirv);
    m_lineOverlay = std::make_unique<LineOverlay>(m_context, renderPass,
                                                  m_pipelines->cameraSetLayout(),
                                                  skeletonVertSpirv, skeletonFragSpirv);

    // Bake the default procedural studio environment synchronously so descriptor set 3 is valid before
    // the first frame. A real HDRI is baked off the render thread (VulkanWindow) and swapped in when
    // ready via applyBakedEnvironment().
    applyBakedEnvironment(bakeEnvironment(generateStudioEnvironment()));
}

Scene::~Scene() {
    // Nothing in flight may reference the pipeline/descriptors when we tear them down. The
    // models go first (their sets come from their own pools but were written against the
    // shared layouts); every other member is an RAII owner released in reverse declaration
    // order.
    vkDeviceWaitIdle(m_context.device());
    m_models.clear();
}

void Scene::applyBakedEnvironment(const BakedEnvironment& baked) {
    // The mesh pipeline samples the specular cubemap + LUT this is about to replace; ensure no in-flight
    // frame is still reading the old IblMaps before it's destroyed. (The expensive CPU bake — SH +
    // prefiltered specular — already happened in bakeEnvironment(), off the render thread for switches.)
    vkDeviceWaitIdle(m_context.device());
    // The BRDF LUT is environment-independent (roughness + NdotV only), so integrate it once and reuse
    // — re-running the ~8M-sample integration on every HDRI swap would be pure waste.
    if (m_brdfLut.data.empty()) {
        m_brdfLut = integrateBrdfLut();
    }
    // The new maps BEFORE anything of the old environment is replaced: their upload can throw
    // (the window catches it and keeps the environment it had), and the diffuse SH must not
    // then be the new environment's beside the old one's specular cube.
    std::unique_ptr<IblMaps> maps = std::make_unique<IblMaps>(m_context, baked.specular, m_brdfLut);
    m_environmentSH = baked.sh;
    m_iblMaps = std::move(maps);
    m_pipelines->writeEnvironment(*m_iblMaps);
}

VkDescriptorSetLayout Scene::iblSetLayout() const { return m_pipelines->iblSetLayout(); }

VkDescriptorSet Scene::iblSet() const { return m_pipelines->iblSet(); }

VkDescriptorSetLayout Scene::cameraSetLayout() const { return m_pipelines->cameraSetLayout(); }

VkDescriptorSet Scene::cameraSet(uint32_t frameIndex) const { return m_pipelines->cameraSet(frameIndex); }

const glm::mat4& Scene::lightViewProj() const { return m_shadowPass->lightViewProj(); }

void Scene::setShowSkeleton(bool on) { m_lineOverlay->setShowSkeleton(on); }

bool Scene::showSkeleton() const { return m_lineOverlay->showSkeleton(); }

void Scene::setVrPointerLines(std::vector<PointerLine> lines) { m_lineOverlay->setPointerLines(std::move(lines)); }
void Scene::setCameraMarkers(std::vector<CameraMarker> markers) { m_lineOverlay->setCameraMarkers(std::move(markers)); }

bool Scene::addModel(const ModelData& data, int attachTo) {
    // (A model is attached to a FIGURE alone: one with a skeleton of its own that is attached to none.)
    Model* figure = modelOrNull(attachTo);
    if (figure != nullptr && !figure->isFigure()) {
        figure = nullptr;
    }
    std::unique_ptr<Model> model = std::make_unique<Model>(m_context, data, m_pipelines->materialSetLayout(),
                                                           m_pipelines->poseSetLayout(),
                                                           m_pipelines->fallbackDiffuse(),
                                                           m_pipelines->fallbackNormal(), figure);
    // A model with no mesh to draw (a file of points or lines alone: no mesh with a triangle) is
    // NOT kept. It has no bounds and no surface, so nothing could pick, select or delete it —
    // yet it counted as a model, was written into a project by its source path and came back
    // as a phantom at every Open.
    if (!model->hasMeshes()) {
        return false;
    }
    ++m_modelsRevision;
    m_models.push_back(std::move(model));
    // THE SHADE OF WHAT IS FITTED ONTO HER (Model::refreshAttachmentOcclusion): her skin under the
    // new arrival — new vertex buffers of hers, so the frames in flight are waited for first.
    if (figure != nullptr && m_models.back()->isAttached()) {
        vkDeviceWaitIdle(m_context.device());
        // (The model is in the scene by now: a shade that cannot be made — new vertex buffers the
        // device has no room for — leaves her skin as it was, and the hair attached all the same.
        // Thrown on from here, the caller read "nothing was added" with a model added.)
        try {
            figure->refreshAttachmentOcclusion();
        } catch (const std::exception& e) {
            std::fprintf(stderr, "[hair] the shade of what is fitted onto her was not made: %s\n", e.what());
        }
    }
    // The new arrival is NOT selected (2026-11-06; the user: "when an object is brought into a
    // scene it should not be selected by default" — until then every import arrived outlined).
    // The selection stays as it was; a figure imported into an empty scene is the posing target
    // all the same, activeFigureIndex() falling back to the first figure until a joint is clicked.
    return true;
}

void Scene::addNullModel() {
    ++m_modelsRevision;
    m_models.push_back(std::make_unique<Model>(Model::NullObject{}));
    // Not selected either (above): the window selects what it creates.
}

void Scene::addSplatModel(const SplatData& data, const glm::mat4& transform) {
    ++m_modelsRevision;
    m_models.push_back(std::make_unique<Model>(m_context, data, m_pipelines->splatSetLayout()));
    m_models.back()->setTransform(transform);
    // Not selected either (above).
}

bool Scene::hasMeshes() const {
    for (const std::unique_ptr<Model>& model : m_models) {
        if (model->hasMeshes()) {
            return true;
        }
    }
    return false;
}

bool Scene::selectedIsSplat() const {
    const int selected = selectedModelIndex();
    return selected >= 0 && m_models[static_cast<std::size_t>(selected)]->splats() != nullptr;
}

void Scene::setDrawForRender(bool forRender) {
    m_drawForRender = forRender;
    for (const std::unique_ptr<Model>& model : m_models) {
        model->setDrawForRender(forRender);
    }
}

bool Scene::hasSplats() const {
    for (const std::unique_ptr<Model>& model : m_models) {
        // (A capture hidden in the Scene panel is none to draw: the photo pass is cleared once
        // and left alone, as after its deletion.)
        if (model->splats() != nullptr && !model->hiddenNow()) {
            return true;
        }
    }
    return false;
}

void Scene::buildSplatOccluderPipeline(VkRenderPass renderPass, const std::vector<char>& vertSpirv,
                                       const std::vector<char>& fragSpirv) {
    m_pipelines->buildDepthCutout(m_context, renderPass, vertSpirv, fragSpirv);
}

void Scene::buildCardCutoutPipeline(VkRenderPass renderPass, const std::vector<char>& vertSpirv,
                                    const std::vector<char>& fragSpirv) {
    m_pipelines->buildCardCutout(m_context, renderPass, vertSpirv, fragSpirv);
}

void Scene::buildShadowCutoutPipeline(const std::vector<char>& vertSpirv, const std::vector<char>& fragSpirv) {
    m_pipelines->buildShadowCutout(m_context, m_shadowPass->shadowMap().renderPass(), vertSpirv, fragSpirv,
                                   ShadowPass::kDepthBiasConstant, ShadowPass::kCardDepthBiasSlope);
}

void Scene::buildOutlineCutoutPipeline(VkRenderPass maskPass, const std::vector<char>& vertSpirv,
                                       const std::vector<char>& fragSpirv) {
    m_pipelines->buildOutlineCutout(m_context, maskPass, vertSpirv, fragSpirv);
}

void Scene::writeCameraUbo(const Camera& camera, uint32_t frameIndex) {
    writeCameraUbo(camera, frameIndex, shadeModeSpec());
}

void Scene::writeCameraUbo(const Camera& camera, uint32_t frameIndex, const ShadeMode& spec) {
    // This frame's camera + lighting block (see fillCameraUbo for what feeds which mode).
    CameraUbo ubo{};
    fillCameraUbo(ubo, camera, m_lighting, spec, m_environmentSH, m_shadowPass->lightViewProj(), m_keyLightDir,
                  m_selectionStyle);
    if (m_cleanFrame) {
        ubo.hover.a = 0.0f; // (a picture — a Cartoon render — shows no hover highlight)
    }
    fillCameraUboToon(ubo, m_toon, camera, static_cast<int>(m_context.sampleCount()));
    // THE HEADLAMP (headlamp.h): a distant light along the line of sight, toward the scene.
    const bool lamp = m_headlamp.lit && !m_headlampHeld;
    const glm::vec3 toward = headlampToward(camera.view());
    if (lamp && m_headlamp.cel && spec.fragMode == kFragModeToon) {
        // NPR / Cel Shading: the cartoon tones are cut from the headlamp's direction instead of
        // the key light's (toon.glsl reads cam.lightDir), so the picture reads as lit from the
        // camera wherever it moves. The key light's shadow is no part of it (a shadow cast along
        // the line of sight falls behind what casts it), and the highlights are the headlamp's
        // specular share of them. The key light is not ALSO in the light loop's stepped light.
        ubo.lightDir = glm::vec4(toward, 0.0f);
        ubo.toonC.x = 0.0f;
        ubo.toonC.y *= m_headlamp.specular;
        fillCameraUboLights(ubo, m_lights, nullptr, toward, m_drawForRender);
    } else {
        fillCameraUboLights(ubo, m_lights, lamp ? &m_headlamp : nullptr, toward, m_drawForRender);
    }
    std::memcpy(m_pipelines->cameraUboData(frameIndex), &ubo, sizeof(ubo));
}

void Scene::recordSplatOccluders(VkCommandBuffer cmd, uint32_t frameIndex, bool opaque, bool fine) {
    if (m_models.empty()) {
        return;
    }
    const VulkanPipeline& hiddenLine = m_pipelines->hiddenLine();
    const VkDescriptorSet cameraSet = m_pipelines->cameraSet(frameIndex);
    const VkDescriptorSet iblSet = m_pipelines->iblSet();
    // (Every mesh pipeline shares one layout: the camera set and the scene-wide set are bound
    // once, as Scene::record binds them.)
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiddenLine.layout(), 0, 1, &cameraSet, 0, nullptr);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiddenLine.layout(), 3, 1, &iblSet, 0, nullptr);
    if (opaque) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiddenLine.handle());
        for (const std::unique_ptr<Model>& model : m_models) {
            model->recordDepthFill(cmd, hiddenLine.layout(), frameIndex);
        }
    }
    // POSESTUDIO_SPLAT_NO_CUTOUT=1: the see-through meshes write no depth, as before 2026-11-12
    // (the A/B: a capture behind a head of hair cards is then drawn over the hair).
    static const bool kNoCutout = std::getenv("POSESTUDIO_SPLAT_NO_CUTOUT") != nullptr;
    if (const VulkanPipeline* cutout = kNoCutout ? nullptr : m_pipelines->depthCutout()) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, cutout->handle());
        for (const std::unique_ptr<Model>& model : m_models) {
            model->recordDepthCutout(cmd, cutout->layout(), frameIndex, fine);
        }
    }
}

void Scene::recordSplats(VkCommandBuffer cmd, const Camera& camera, uint32_t frameIndex, bool asyncSort,
                         const glm::vec4& cut) {
    if (!hasSplats()) {
        return;
    }
    const VulkanPipeline& pipeline = m_pipelines->splat();
    const VkDescriptorSet cameraSet = m_pipelines->cameraSet(frameIndex);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.handle());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.layout(), 0, 1, &cameraSet, 0, nullptr);
    for (const std::unique_ptr<Model>& model : m_models) {
        SplatCloud* cloud = model->splats();
        if (cloud == nullptr || model->hiddenNow()) {
            continue;
        }
        // The ORDER buffer's slot: the desktop frames alternate theirs with the frame in flight;
        // VR Mode's two eyes — one VR frame in flight, waited for before the next records, and
        // the same far-first order for both (it is the view direction's alone) — share slot 0,
        // so the order is copied once a frame, not once an eye.
        const uint32_t orderSlot = splatOrderSlot(frameIndex, asyncSort);
        cloud->prepareFrame(camera, model->transform(), orderSlot, asyncSort);
        cloud->record(cmd, pipeline.layout(), orderSlot, camera, model->transform(), cut);
    }
}

int Scene::selectedModelIndex() const {
    return (m_selectedModel >= 0 && static_cast<std::size_t>(m_selectedModel) < m_models.size())
               ? m_selectedModel
               : -1;
}

void Scene::setLights(std::vector<SceneLight> lights) {
    m_lights = std::move(lights);
    ++m_lightsRevision;
    if (m_selectedLight >= static_cast<int>(m_lights.size())) {
        m_selectedLight = -1;
    }
}

int Scene::selectedLight() const {
    return (m_selectedLight >= 0 && static_cast<std::size_t>(m_selectedLight) < m_lights.size()) ? m_selectedLight : -1;
}

void Scene::setSelectedLight(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= m_lights.size()) {
        index = -1;
    }
    if (index >= 0) {
        setSelectedModel(-1); // a light and a model are never selected together
    }
    if (index != m_selectedLight) {
        m_selectedLight = index;
        ++m_lightsRevision; // (the Lights tab shows the selection)
    }
}

bool Scene::subjectBounds(glm::vec3& outMin, glm::vec3& outMax) const {
    const int figure = activeFigureIndex();
    // (Where she IS — Model::posedBounds — not her bind box where she was imported.)
    if (figure >= 0 && m_models[static_cast<std::size_t>(figure)]->posedBounds(outMin, outMax)) {
        return true;
    }
    return unionBounds(outMin, outMax);
}

bool Scene::unionBounds(glm::vec3& outMin, glm::vec3& outMax) const {
    // What the scene is OF: not the scenery it stands in (a cyclorama: Model::isBackdrop) nor a
    // null, which has nothing to look at — unless there is nothing else.
    bool subjects = false;
    for (const std::unique_ptr<Model>& model : m_models) {
        subjects = subjects || (!model->isBackdrop() && !model->isNull());
    }
    bool any = false;
    outMin = glm::vec3(std::numeric_limits<float>::max());
    outMax = glm::vec3(std::numeric_limits<float>::lowest());
    for (const std::unique_ptr<Model>& model : m_models) {
        if (subjects && (model->isBackdrop() || model->isNull())) {
            continue;
        }
        glm::vec3 a;
        glm::vec3 b;
        if (model->posedBounds(a, b)) {
            outMin = glm::min(outMin, a);
            outMax = glm::max(outMax, b);
            any = true;
        }
    }
    return any;
}

void Scene::setSelectedModel(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= m_models.size()) {
        index = -1;
    }
    if (index >= 0 && m_selectedLight >= 0) {
        m_selectedLight = -1; // a light and a model are never selected together
        ++m_lightsRevision;
    }
    const int previous = selectedModelIndex();
    if (index == previous) {
        return;
    }
    // The outgoing selection's joint selection goes away — a joint
    // selection on a model that isn't the selection would contradict the outline.
    if (previous >= 0 && m_models[static_cast<std::size_t>(previous)]->isFigure()) {
        m_models[static_cast<std::size_t>(previous)]->setSelectedBone(-1);
    }
    m_selectedModel = index;
    m_selectedZone = -1; // another object: the Materials tab shows its first material until a click or a pick
    m_selectedZones.clear();
    if (index >= 0 && m_models[static_cast<std::size_t>(index)]->isFigure()) {
        m_activeFigure = index; // the selected figure is the posing target
    }
    // (A hair attached to a figure, selected, is an object of its own: the figure it is attached to
    // stays the posing target, and nothing of hers is posed while it is the selection — figureModel.)
}

bool Scene::framingBounds(glm::vec3& outMin, glm::vec3& outMax) const {
    const int selected = selectedModelIndex();
    if (selected >= 0) {
        return m_models[static_cast<std::size_t>(selected)]->posedBounds(outMin, outMax);
    }
    return unionBounds(outMin, outMax);
}

void Scene::removeModel(std::size_t index) {
    if (index < m_models.size()) {
        ++m_modelsRevision;
        // (An attached model leaves its figure's skin as the rest of what she wears shades it:
        // Model::refreshAttachmentOcclusion, once it has gone. The device is idle — deleteModel.)
        Model* figure = nullptr;
        if (const Model* host = m_models[index]->attachedTo(); host != nullptr) {
            for (const std::unique_ptr<Model>& candidate : m_models) {
                if (candidate.get() == host) {
                    figure = candidate.get();
                }
            }
        }
        m_models.erase(m_models.begin() + static_cast<std::ptrdiff_t>(index));
        if (figure != nullptr) {
            // (As in addModel: the model is gone by now, and a shade that cannot be re-made — new
            // vertex buffers the device has no room for — leaves her skin as it was. Thrown on
            // from here it left a Qt event handler: the delete's.)
            try {
                figure->refreshAttachmentOcclusion();
            } catch (const std::exception& e) {
                std::fprintf(stderr, "[hair] the shade of what is fitted onto her was not re-made: %s\n", e.what());
            }
        }
        m_pinPointMark = PinPointRef{}; // (a lit joined-pin marker names its model by index: the next hover lights it again)
        // Keep the active figure pointing at the same model (indices above shift down); the
        // deleted figure itself falls back to the first remaining one. The selection likewise
        // follows its model, and a deleted selection leaves nothing selected.
        if (m_activeFigure == static_cast<int>(index)) {
            m_activeFigure = -1;
        } else if (m_activeFigure > static_cast<int>(index)) {
            --m_activeFigure;
        }
        if (m_selectedModel == static_cast<int>(index)) {
            m_selectedModel = -1;
            m_selectedZone = -1;
            m_selectedZones.clear();
        } else if (m_selectedModel > static_cast<int>(index)) {
            --m_selectedModel;
        }
    }
}

std::vector<std::unique_ptr<Model>> Scene::takeModels(const std::vector<int>& indices) {
    std::vector<std::unique_ptr<Model>> taken(indices.size());
    // The last first, so that every index still to come names the model it named.
    for (std::size_t n = indices.size(); n-- > 0;) {
        const int index = indices[n];
        if (index < 0 || static_cast<std::size_t>(index) >= m_models.size()) {
            continue;
        }
        taken[n] = std::move(m_models[static_cast<std::size_t>(index)]);
        if (taken[n]) {
            taken[n]->setHoverBone(-1); // (a model kept out of the scene comes back unlit)
        }
        m_models.erase(m_models.begin() + index);
        if (m_activeFigure == index) {
            m_activeFigure = -1;
        } else if (m_activeFigure > index) {
            --m_activeFigure;
        }
        if (m_selectedModel == index) {
            m_selectedModel = -1;
            m_selectedZone = -1;
            m_selectedZones.clear();
        } else if (m_selectedModel > index) {
            --m_selectedModel;
        }
    }
    ++m_modelsRevision;
    m_pinPointMark = PinPointRef{};
    return taken;
}

void Scene::putModels(const std::vector<int>& indices, std::vector<std::unique_ptr<Model>>& models) {
    for (std::size_t n = 0; n < indices.size() && n < models.size(); ++n) {
        if (!models[n]) {
            continue;
        }
        const int index = std::clamp(indices[n], 0, static_cast<int>(m_models.size()));
        m_models.insert(m_models.begin() + index, std::move(models[n]));
        if (m_activeFigure >= index) {
            ++m_activeFigure;
        }
        if (m_selectedModel >= index) {
            ++m_selectedModel;
        }
    }
    models.clear();
    ++m_modelsRevision;
    m_pinPointMark = PinPointRef{};
}

std::vector<int> Scene::attachmentsOf(int index) const {
    std::vector<int> out;
    const Model*     model = modelOrNull(index);
    if (model == nullptr) {
        return out;
    }
    for (const Model* attached : model->attachments()) {
        for (std::size_t i = 0; i < m_models.size(); ++i) {
            if (m_models[i].get() == attached) {
                out.push_back(static_cast<int>(i));
                break;
            }
        }
    }
    return out;
}

int Scene::attachedToIndex(int index) const {
    const Model* model = modelOrNull(index);
    const Model* figure = model != nullptr ? model->attachedTo() : nullptr;
    for (std::size_t i = 0; figure != nullptr && i < m_models.size(); ++i) {
        if (m_models[i].get() == figure) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void Scene::clearModels() {
    ++m_modelsRevision;
    m_models.clear();     // destructors free buffers/descriptors, as the last removeModel would
    m_pinPointMark = PinPointRef{};
    m_selectedZone = -1;
    m_selectedZones.clear();
    m_selectedModel = -1; // the selection with them — DIRECTLY: setSelectedModel(-1) reads the
                          // selection through the bounds check, which an empty list already fails,
                          // and returned early with the old index kept; the next model imported
                          // into that slot then arrived selected (File → New / Open, 2026-11-07)
    m_activeFigure = -1;  // no posing target
}

std::size_t Scene::modelCount() const {
    return m_models.size();
}

Model* Scene::modelAt(std::size_t index) {
    return index < m_models.size() ? m_models[index].get() : nullptr;
}

const Model* Scene::modelAt(std::size_t index) const {
    return index < m_models.size() ? m_models[index].get() : nullptr;
}

Model* Scene::modelOrNull(int index) {
    return index >= 0 ? modelAt(static_cast<std::size_t>(index)) : nullptr;
}

const Model* Scene::modelOrNull(int index) const {
    return index >= 0 ? modelAt(static_cast<std::size_t>(index)) : nullptr;
}

void Scene::recordShadowPass(VkCommandBuffer cmd, uint32_t frameIndex) {
    // This frame's key direction, shared with record()'s UBO fill (computed once per frame here,
    // since this pass always runs first).
    m_keyLightDir = keyLightDirection(m_lighting, isPbr());
    if (m_shadowPass->fit(m_models, m_keyLightDir, m_lighting.shadowsEnabled)) {
        // THE MASKED CARDS CAST (2026-12-18) where the photoreal modes cut them (record()): hair
        // on the forehead, the face and the floor, hair over the hair beneath it. Not in the
        // cartoon renderer, whose tones and floor shadow stay as they were drawn, nor while
        // POSESTUDIO_CARDS_BLENDED=1 draws the cards blended as before;
        // POSESTUDIO_CARDS_NO_SHADOW=1 leaves their shadow out alone (the A/B).
        static const bool cardsBlended = envSet("POSESTUDIO_CARDS_BLENDED");
        static const bool cardsNoShadow = envSet("POSESTUDIO_CARDS_NO_SHADOW");
        const bool cardsCast = !cardsBlended && !cardsNoShadow && shadeModeSpec().fragMode != kFragModeToon;
        m_shadowPass->record(cmd, m_models, frameIndex, cardsCast ? m_pipelines->shadowCutout() : nullptr);
    }
}

bool Scene::recordOutlinePass(VkCommandBuffer cmd, const Camera& camera, uint32_t frameIndex,
                              const OutlineMask& mask, bool asyncSort) {
    const int selected = selectedModelIndex();
    if (selected < 0) {
        return false; // nothing selected: skip the pass; the composite draws no outline
    }
    // (A splat scene's order slot as recordSplats picks it: VR Mode's eyes share slot 0.)
    const uint32_t orderSlot = splatOrderSlot(frameIndex, asyncSort);
    return m_outlinePass->record(cmd, camera, frameIndex, mask, *m_models[static_cast<std::size_t>(selected)],
                                 m_pipelines->cameraSet(frameIndex), orderSlot, asyncSort, m_pipelines->outlineCutout(),
                                 m_pipelines->iblSet());
}

void Scene::recordOverlays(VkCommandBuffer cmd, const Camera& camera, uint32_t frameIndex) {
    writeCameraUbo(camera, frameIndex);
    recordLineOverlay(cmd, camera, frameIndex);
}

void Scene::recordLineOverlay(VkCommandBuffer cmd, const Camera& camera, uint32_t frameIndex) {
    // --- Line overlays (skeleton, pins, light markers, the orthographic floor line), models or
    // not. --- Their own draw, AFTER the floor grid in the rasterized modes (the renderer calls
    // this once the grid is in: recordScenePasses), so the grid's lines and its contact shadow
    // never blend over a marker.
    if (m_cleanFrame) {
        return; // a picture, not the viewport: no overlay
    }
    // The skeleton follows the ACTIVE figure (the posing target), not figureModel(): Show
    // Skeleton is a view toggle, so selecting a plain model beside a figure must not blank the
    // figure's bones — only the posing utilities go quiet in that state (see figureModel()).
    const int overlayFigure = activeFigureIndex();
    m_lineOverlay->record(cmd, camera, m_pipelines->cameraSet(frameIndex), m_models,
                          overlayFigure >= 0 ? m_models[static_cast<std::size_t>(overlayFigure)].get() : nullptr,
                          modelOrNull(selectedModelIndex()), m_lights, selectedLight(), m_pinPointMark, frameIndex);
}

void Scene::record(VkCommandBuffer cmd, const Camera& camera, uint32_t frameIndex,
                   const std::function<void()>& underSeeThrough) {
    const VulkanPipeline* wire = m_pipelines->wire();
    bool                  underDrawn = false;
    const auto            drawUnder = [&]() {
        if (underSeeThrough && !underDrawn) {
            underSeeThrough();
            underDrawn = true;
        }
    };

    // The mode's row, with one substitution: on a device without fillModeNonSolid there is no
    // wire pipeline, and a row whose drawing IS the wires (Wireframe, Hidden Line) would leave
    // the figure invisible — draw its surface as Clay instead so the model stays on screen.
    ShadeMode spec = shadeModeSpec();
    if (spec.wireframe && wire == nullptr) {
        spec.wireframe = false;
        if (spec.fill != FillKind::Shaded) {
            spec.fill = FillKind::Shaded;
            spec.fragMode = kFragModeClay;
        }
    }

    // Update this frame's camera + lighting UBO, for the substituted row.
    writeCameraUbo(camera, frameIndex, spec);
    const VkDescriptorSet cameraSet = m_pipelines->cameraSet(frameIndex);
    const VkDescriptorSet iblSet = m_pipelines->iblSet();

    // HDRI backdrop first (PBR mode only — the stylized modes keep the flat viewport clear): the
    // environment that lights the figure, visible behind it. Depth test/write are off in its
    // pipeline, so everything after simply draws over it. Runs even with no models — an empty
    // PBR viewport still shows the environment. Backdrop mode 0 ("Off", an Environment-panel
    // dial) skips it, leaving the flat viewport grey — and so does the IMAGE mode, whose picture
    // the renderer has drawn already (BackdropLayer: in every shade mode). Nor a transparent
    // picture's (setEnvironmentBackdropHeld).
    if (isPbr() && !m_environmentBackdropHeld &&
        (m_lighting.backdropMode == kBackdropEnvironment || m_lighting.backdropMode == kBackdropDome)) {
        const VulkanPipeline& background = m_pipelines->background();
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, background.handle());
        const VkDescriptorSet bgSets[2] = {cameraSet, iblSet};
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, background.layout(), 0, 2,
                                bgSets, 0, nullptr);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    }

    if (!m_models.empty()) {
        const VulkanPipeline& opaque = m_pipelines->opaque();
        // Every mesh pipeline shares one layout: the camera set (0) and the scene-global IBL/shadow
        // set (3) are bound once here and stay bound through the surface and wire passes below;
        // set 1 (material) is bound per mesh and set 2 (pose) per model.
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, opaque.layout(), 0, 1,
                                &cameraSet, 0, nullptr);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, opaque.layout(), 3, 1,
                                &iblSet, 0, nullptr);

        // --- The surface: the lit passes, a hidden-line depth fill, or nothing (see ShadeMode). ---
        if (spec.fill == FillKind::Shaded) {
            // Opaque pass first.
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, opaque.handle());
            for (const std::unique_ptr<Model>& model : m_models) {
                model->recordOpaque(cmd, opaque.layout(), frameIndex, !m_cleanFrame);
            }
            // The MASKED CARDS — hair, its scalp cap, lashes, brows — are drawn as solid
            // surfaces cut along their masks, here, with the opaque meshes (meshcutout.frag):
            // they write depth, so a card is hidden by what lies in front of it and hides what
            // lies behind, whatever order they come in. THE CARTOON RENDERER cuts every masked
            // card (blended, a card writes no depth and records nothing for the line passes, so
            // the lines drawn over a head of hair would be those of the scalp under it); THE
            // PHOTOREAL MODES every one that does not transmit (2026-12-18: blended and sorted
            // mesh by mesh, a hair's scalp cap — solid on top — was drawn over the cards lying on
            // it, and the cards were a thin veil where a render has hair).
            // POSESTUDIO_CARDS_BLENDED=1 blends them in the photoreal modes, as before.
            static const bool     cardsBlended = envSet("POSESTUDIO_CARDS_BLENDED");
            const bool            cartoon = spec.fragMode == kFragModeToon;
            const CardCut         cutRule = cartoon ? CardCut::Cartoon : CardCut::Photoreal;
            const VulkanPipeline* cutout = (cartoon || !cardsBlended) ? m_pipelines->cardCutout() : nullptr;
            // ... and leaves an eye's DRESSING out (Mesh::isEyeDressing: the lids' shadow shell,
            // the tear line) once the picture is a cartoon: a drawn eye's white is white.
            const bool noEyeDressing = spec.fragMode == kFragModeToon && m_toon.cartoon >= 0.3f;
            if (cutout != nullptr) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, cutout->handle());
                for (const std::unique_ptr<Model>& model : m_models) {
                    model->recordCutoutCards(cmd, cutout->layout(), frameIndex, cutRule, !m_cleanFrame, noEyeDressing);
                }
            }
            // THE FLOOR GRID between the solid and the see-through (the header says why), and the
            // mesh pipelines' scene-wide sets bound again after it: its own pipeline bound the
            // scene's set 3 at its index 0.
            if (underSeeThrough) {
                drawUnder();
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, opaque.layout(), 0, 1,
                                        &cameraSet, 0, nullptr);
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, opaque.layout(), 3, 1,
                                        &iblSet, 0, nullptr);
            }
            // ... then every model's see-through meshes, sorted together.
            recordTransparent(cmd, camera, frameIndex, cutout != nullptr ? std::optional<CardCut>(cutRule) : std::nullopt,
                              noEyeDressing);
        } else if (spec.fill == FillKind::HiddenLine) {
            // Depth only (color writes masked): the surface hides what's behind it and shows the
            // viewport's clear color; the wire pass then draws only the edges facing the camera.
            const VulkanPipeline& hiddenLine = m_pipelines->hiddenLine();
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiddenLine.handle());
            for (const std::unique_ptr<Model>& model : m_models) {
                model->recordDepthFill(cmd, hiddenLine.layout(), frameIndex);
            }
        }

        // --- Wireframe: every mesh's triangle edges, over the surface or on their own. ---
        if (spec.wireframe && wire != nullptr) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, wire->handle());
            for (const std::unique_ptr<Model>& model : m_models) {
                model->recordWire(cmd, wire->layout(), frameIndex);
            }
        }
    }
    // The floor grid in the other fills, and in an empty scene: last, where it always was.
    drawUnder();
    // (The line overlays — skeleton, pins, light markers, the orthographic floor line — are NOT
    // recorded here: the renderer calls recordLineOverlay after this, so that the markers stand
    // over the grid and its contact shadow.)
}

void Scene::recordTransparent(VkCommandBuffer cmd, const Camera& camera, uint32_t frameIndex,
                              std::optional<CardCut> cutCards, bool skipEyeDressing) {
    // Transparent pass: alpha-blended, depth-write off, drawn after all opaque geometry so
    // it blends over what's behind it (e.g. the eye's moisture/cornea over the iris).
    // EVERY model's transparent meshes are sorted back-to-front TOGETHER, by their posed
    // centroids (Model::posedCentroid) — a per-model sort in import order drew a
    // translucent object imported first before a figure's eye behind it, and a bind-pose
    // key mis-ordered the shells of a figure lying on its back.
    const glm::vec3 camPos = camera.position();
    // A photoreal cut card is drawn here a second time, as its FRINGE (see the header).
    static const bool     noFringe = envSet("POSESTUDIO_CARDS_NO_FRINGE");
    const VulkanPipeline* fringePipeline =
        (cutCards && *cutCards == CardCut::Photoreal && !noFringe) ? m_pipelines->cardFringe() : nullptr;
    m_transparentScratch.clear();
    for (const std::unique_ptr<Model>& model : m_models) {
        for (const Mesh* mesh : model->transparentMeshes()) {
            const bool cut = cutCards && mesh->isCutCard(*cutCards);
            if ((cut && fringePipeline == nullptr) || (skipEyeDressing && mesh->isEyeDressing())) {
                continue;
            }
            const glm::vec3 d = model->posedCentroid(*mesh) - camPos;
            m_transparentScratch.push_back({glm::dot(d, d), model.get(), mesh, cut});
        }
    }
    std::sort(m_transparentScratch.begin(), m_transparentScratch.end(),
              [](const TransparentDraw& a, const TransparentDraw& b) {
                  return a.distSq > b.distSq; // farthest first
              });
    const VulkanPipeline& transparent = m_pipelines->transparent();
    const VulkanPipeline& transmitMultiply = m_pipelines->transmitMultiply();
    const VulkanPipeline& transmitAdd = m_pipelines->transmitAdd();
    const VkPipelineLayout layout = transparent.layout(); // (every mesh variant shares it)
    VkPipeline boundPipeline = VK_NULL_HANDLE;
    const auto bindPipeline = [&](const VulkanPipeline& pipeline) {
        if (pipeline.handle() != boundPipeline) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.handle());
            boundPipeline = pipeline.handle();
        }
    };
    Model* bound = nullptr; // whose pose set (2) is currently bound
    for (const TransparentDraw& draw : m_transparentScratch) {
        if (draw.model != bound) {
            draw.model->bindPose(cmd, layout, 2, frameIndex);
            bound = draw.model;
        }
        // (A clean frame — a picture, not the viewport — tints no selected joint.)
        const int highlight = m_cleanFrame ? -1 : draw.model->highlightBone();
        const int twin = m_cleanFrame ? -1 : draw.model->selectedHighlightTwin();
        if (draw.fringe) {
            bindPipeline(*fringePipeline);
            draw.mesh->record(cmd, layout, draw.model->transform(), MeshDrawKind::Transparent, highlight, twin);
            continue;
        }
        if (draw.mesh->isTransmissive()) {
            // TRANSMISSION: two draws — the frame behind the zone multiplied by what it
            // lets through (a per-channel tint), then its own reflection and what is
            // left of its diffuse added (ScenePipelines::transmitMultiply / transmitAdd).
            bindPipeline(transmitMultiply);
            draw.mesh->record(cmd, layout, draw.model->transform(), MeshDrawKind::TransmitMultiply, highlight, twin);
            bindPipeline(transmitAdd);
            draw.mesh->record(cmd, layout, draw.model->transform(), MeshDrawKind::TransmitAdd, highlight, twin);
            continue;
        }
        bindPipeline(transparent);
        draw.mesh->record(cmd, layout, draw.model->transform(), MeshDrawKind::Transparent, highlight, twin);
    }
}

const Model* Scene::figureModel() const {
    const int active = activeFigureIndex();
    if (active < 0) {
        return nullptr;
    }
    const int selected = selectedModelIndex();
    if (selected >= 0 && selected != active) {
        return nullptr; // a different model is the selection: nothing to pose
    }
    return m_models[static_cast<std::size_t>(active)].get();
}

Model* Scene::figureModel() {
    return const_cast<Model*>(static_cast<const Scene*>(this)->figureModel());
}

int Scene::activeFigureIndex() const {
    if (m_activeFigure >= 0 && static_cast<std::size_t>(m_activeFigure) < m_models.size() &&
        m_models[static_cast<std::size_t>(m_activeFigure)]->isFigure()) {
        return m_activeFigure;
    }
    for (std::size_t i = 0; i < m_models.size(); ++i) {
        if (m_models[i]->isFigure()) {
            return static_cast<int>(i); // the first figure until one is clicked
        }
    }
    return -1;
}

void Scene::setActiveFigure(int index) {
    if (index >= 0 && static_cast<std::size_t>(index) < m_models.size() &&
        m_models[static_cast<std::size_t>(index)]->isFigure()) {
        m_activeFigure = index;
        setSelectedModel(index); // the posing target is the selection (and the outline)
    }
}

bool Scene::hasPosableFigure() const { return figureModel() != nullptr; }

bool Scene::hasSelectedBone() const {
    const Model* fig = figureModel();
    return fig != nullptr && fig->selectedBone() >= 0;
}

int Scene::selectBoneByName(const std::string& name) {
    Model* fig = figureModel();
    return fig ? fig->selectBoneByName(name) : -1;
}

} // namespace pose
