// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_render.cpp
 * @brief VulkanWindow's side of a production render: the scene captured for a render engine.
 *        (A TU of VulkanWindow — see vulkanwindow.h for the class and its other TUs.)
 *
 * captureRenderScene() freezes what the viewport shows into a RenderSnapshot (rendersnapshot.h):
 *   - every mesh AS POSED (Model::bakePosedMesh: the vertex stage on the CPU), with its zone's
 *     material translated by scene/renderexport and its TEXTURES — the zone's own decoded
 *     images, shared, with the zone's OVERLAYS painted into the maps they touch exactly as the
 *     viewport's bindings carry them (overlaid(): the same compositor, the same cache), except
 *     that an overlay's bump stays in the bump map (the viewport alone folds it into its normal
 *     map); and a zone with a DISPLACEMENT map subdivided and displaced by it here
 *     (scene/meshdisplace.h: the engine is handed the displaced surface as a plain mesh);
 *   - the camera as framed, the key light as a sun, the environment — the panorama's FILE where
 *     one lights the scene (the engine reads it at full resolution) with the factor the viewport
 *     normalized it by, else the procedural studio's pixels — and the backdrop;
 *   - how the viewport shows it (exposure, tonemap, size).
 * Gaussian splat scenes are left out and counted: a path tracer has no triangles to trace there.
 *
 * ALSO HERE, each beside the capture it belongs to:
 *   - captureRenderLightingOnly(): the lighting half alone (the lights, the environment, the
 *     floor) — what the Rendered viewport mode sends when only a light or a dial moved;
 *   - renderStamp(): what a render would read, as a number that moves when any of it changes —
 *     what the Render window greys its Render button by;
 *   - captureSplatLayers(): a scene's Gaussian splats drawn as a render's two layers at the
 *     render's size, with the environment backdrop a render draws behind them
 *     (render/splatcomposite.h says what a render does with them);
 *   - preferredRenderDevice(): the device a render this window starts on its own uses;
 *   - traceSnapshot(): POSESTUDIO_RENDER_TRACE's dump of what the engine is handed;
 *   - scriptRender(): the scripted in-app test's `render` (the rule of vulkanwindow.h's file
 *     comment: a feature's scripted command is defined in the feature's file).
 */

#include "vulkanwindow.h"

#include "backdropimage.h" // the image backdrop as a render's plate
#include "constants.h" // PREF_RENDER_DEVICE
#include "environment.h"
#include "environmentsource.h" // loadEnvironmentImage (a render's backdrop behind a splat scene)
#include "enhanceservice.h" // the scripted `render … enhance … model=`: the models listed
#include "enhancestage.h" // the scripted `render … enhance`
#include "ikrig.h" // the rig's roles: which bones are a hand's, a foot's
#include "importformats.h"
#include "lightingsettings.h"
#include "materialparams.h"
#include "meshdisplace.h"
#include "model.h"
#include "ikscript.h" // the scripted test's `render`
#include "preferencesmanager.h"
#include "renderexport.h"
#include "renderparts.h" // the close-ups' hands and feet
#include "renderscene.h"
#include "rendersession.h"
#include "rendersnapshot.h"
#include "scene.h"
#include "splatcomposite.h" // displayEncode / displayDecode: the picture's display transform
#include "vulkanrenderer.h"
#include "vulkanwindow_script_detail.h" // say: the scripted test's log line

#include "parallelfor.h"

#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QImage>
#include <QPointer>
#include <QStringList>
#include <QTimer>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cmath>
#include <exception>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace pose {

namespace {

/// What each bone of @p model is to AI Enhance's close-ups (a RenderPartLabel a bone): the hand
/// with its carpals and fingers, the foot with its heel, mid-foot, ball and toes, by side, and the
/// head with its face rig (jaw, eyes and the rest) — read off the rig's roles (rigroles.h). A bone with no such role takes its parent's (a helper or a
/// prop anchor under a hand); every other bone is none. Empty for a model with no rig.
std::vector<std::uint8_t> renderPartOfBones(const Model& model) {
    const Armature& armature = model.armature();
    const IkRig*    rig = armature.ikRig();
    const std::size_t bones = armature.boneCount();
    if (rig == nullptr || bones == 0) {
        return {};
    }
    const RigRoles& roles = rig->roles();
    std::vector<std::uint8_t> part(bones, kRenderPartNone);
    bool any = false;
    for (std::size_t b = 0; b < bones; ++b) { // (parents precede children: a parent's label is known)
        const RigRoleTag& tag = roles.tag(static_cast<int>(b));
        const bool left = tag.side == RigSide::Left;
        const bool right = tag.side == RigSide::Right;
        switch (tag.role) {
        case RigRole::Hand:
        case RigRole::Carpal:
        case RigRole::Finger:
            part[b] = left ? kRenderPartLeftHand : right ? kRenderPartRightHand : kRenderPartNone;
            break;
        case RigRole::Foot:
        case RigRole::Heel:
        case RigRole::Metatarsal:
        case RigRole::Ball:
        case RigRole::Toe:
            part[b] = left ? kRenderPartLeftFoot : right ? kRenderPartRightFoot : kRenderPartNone;
            break;
        case RigRole::Head:
        case RigRole::Jaw:
        case RigRole::Eye:
        case RigRole::Face:
            part[b] = kRenderPartFace;
            break;
        case RigRole::Helper:
        case RigRole::Other: {
            const int parent = armature.boneParent(b);
            part[b] = parent >= 0 ? part[static_cast<std::size_t>(parent)] : kRenderPartNone;
            break;
        }
        default:
            break;
        }
        any = any || part[b] != kRenderPartNone;
    }
    return any ? part : std::vector<std::uint8_t>();
}

/// A mesh's vertices labelled by the bone that weighs most on each (@p boneParts:
/// renderPartOfBones). Empty when none of them is a hand's, a foot's or the face's.
std::vector<std::uint8_t> renderPartLabels(const Mesh& mesh, const std::vector<std::uint8_t>& boneParts) {
    if (boneParts.empty()) {
        return {};
    }
    const std::vector<Vertex>& vertices = mesh.cpuVertices();
    std::vector<std::uint8_t> labels(vertices.size(), kRenderPartNone);
    bool any = false;
    for (std::size_t v = 0; v < vertices.size(); ++v) {
        const Vertex& in = vertices[v];
        int   best = 0;
        float weight = in.weights[0];
        for (int k = 1; k < 4; ++k) {
            if (in.weights[k] > weight) {
                weight = in.weights[k];
                best = k;
            }
        }
        const std::size_t joint = in.joints[best];
        if (joint < boneParts.size()) {
            labels[v] = boneParts[joint];
            any = any || labels[v] != kRenderPartNone;
        }
    }
    return any ? labels : std::vector<std::uint8_t>();
}

/// POSESTUDIO_RENDER_TRACE=1: what a render engine is handed — every zone's material in the
/// interface's own terms, the lights, the environment. The first thing to read when a render
/// and the viewport disagree about a surface.
void traceSnapshot(const RenderSnapshot* snapshot) {
    using renderapi::MapSlot;
    const renderapi::Environment& environment = snapshot->description.environment;
    const auto map = [](const renderapi::Material& m, MapSlot slot) {
        return m.maps[static_cast<int>(slot)].image >= 0 ? '+' : '-';
    };
    for (std::size_t i = 0; i < snapshot->meshes.size(); ++i) {
        const renderapi::Mesh&     mesh = snapshot->meshes[i];
        const renderapi::Material& m = snapshot->materials[static_cast<std::size_t>(mesh.material)];
        std::fprintf(stderr,
                     "[render] %-22s %7u tris  base %.2f %.2f %.2f  metal %.2f  rough %.2f  spec %.2f  ior %.2f  "
                     "opacity %.2f  transmission %.2f (%.2f %.2f %.2f at %.3f m, rough %.2f)%s  sss %.2f (%.4f %.4f %.4f m)  coat %.2f/%.2f  "
                     "sheen %.2f  emission %.2f  normal %.2f  bump %.2f  maps base%c cut%c rough%c metal%c spec%c "
                     "normal%c bump%c sss%c\n",
                     mesh.name != nullptr ? mesh.name : "", mesh.indexCount / 3, m.baseColor[0], m.baseColor[1],
                     m.baseColor[2], m.metallic, m.roughness, m.specular, m.ior, m.opacity, m.transmission,
                     m.transmissionColor[0], m.transmissionColor[1], m.transmissionColor[2], m.transmissionDepth,
                     m.transmissionRoughness,
                     (m.flags & renderapi::kMaterialThinWalled) != 0 ? " thin" : "", m.subsurface, m.subsurfaceRadius[0],
                     m.subsurfaceRadius[1], m.subsurfaceRadius[2], m.coat, m.coatRoughness, m.sheen, m.emissionStrength,
                     m.normalStrength, m.bumpStrength, map(m, MapSlot::BaseColor), map(m, MapSlot::Opacity),
                     map(m, MapSlot::Roughness), map(m, MapSlot::Metallic), map(m, MapSlot::Specular),
                     map(m, MapSlot::Normal), map(m, MapSlot::Bump), map(m, MapSlot::Subsurface));
        // (The tangent frame a normal map is read in: the bitangents' handedness, and the
        // map's convention as the engine is told it.)
        std::size_t right = 0;
        std::size_t left = 0;
        for (const glm::vec4& t : snapshot->geometry[i].tangents) {
            right += t.w > 0.5f ? 1u : 0u;
            left += t.w < -0.5f ? 1u : 0u;
        }
        std::fprintf(stderr, "[render] %-22s tangent handedness +1: %zu, -1: %zu; normal map read as %s\n", "", right, left,
                     (m.flags & renderapi::kMaterialFlipNormalY) != 0 ? "DirectX-style" : "OpenGL-style");
    }
    for (const renderapi::Light& light : snapshot->lights) {
        static const char* const kKinds[] = {"sun", "point", "spot", "area"};
        std::fprintf(stderr,
                     "[render] %s light at %.2f %.2f %.2f  shining %.2f %.2f %.2f  color %.2f %.2f %.2f  strength %.2f  "
                     "angle %.1f deg  radius %.3f  size %.2f x %.2f\n",
                     kKinds[static_cast<int>(light.type) & 3], light.position[0], light.position[1], light.position[2],
                     light.direction[0], light.direction[1], light.direction[2], light.color[0], light.color[1],
                     light.color[2], light.strength, light.angle * 57.29578f, light.radius, light.sizeU, light.sizeV);
    }
    std::fprintf(stderr,
                 "[render] environment %s  strength %.3f  ambient %.3f  rotation %.1f deg  backdrop %d (%.3f %.3f %.3f x %.2f)  "
                 "floor shadows %d  exposure %.2f  tonemap %d\n",
                 environment.file != nullptr ? environment.file : "(studio)", environment.strength, environment.ambient,
                 environment.rotation * 57.29578f, static_cast<int>(environment.backdrop), environment.backdropColor[0],
                 environment.backdropColor[1], environment.backdropColor[2], environment.backdropStrength,
                 snapshot->description.floorShadows, snapshot->viewSettings.exposure,
                 snapshot->viewSettings.tonemap ? 1 : 0);
    std::fflush(stderr);
}

} // namespace

QString VulkanWindow::preferredRenderDevice() {
    const QString chosen = PreferencesManager::instance().getValue(Constants::PREF_RENDER_DEVICE).toString();
    for (const RenderDevice& device : RenderSession::devices()) {
        if (!chosen.isEmpty() && device.id == chosen) {
            return chosen;
        }
    }
    return RenderSession::defaultDeviceId();
}

const std::vector<glm::vec3>& VulkanWindow::studioEnvironmentPixels() const {
    // (Made once: see RenderSnapshot::environmentPixels.)
    if (!m_studioEnvironment) {
        EnvironmentImage studio = generateStudioEnvironment();
        normalizeEnvironmentLuminance(studio, kEnvironmentAverageLuminance); // (the pixels carry the factor)
        m_studioEnvironmentWidth = studio.width;
        m_studioEnvironmentHeight = studio.height;
        m_studioEnvironment = std::make_shared<const std::vector<glm::vec3>>(std::move(studio.pixels));
    }
    return *m_studioEnvironment;
}

void VulkanWindow::captureRenderLighting(RenderSnapshot& snapshotRef) const {
    RenderSnapshot* const   snapshot = &snapshotRef;
    const Scene&            live = scene();
    const LightingSettings& lighting = live.lightingSettings();

    // --- The environment: the panorama that lights the scene now, or the procedural studio ---
    renderapi::Environment& environment = snapshot->description.environment;
    float                   luminanceScale = 1.0f;
    if (!m_appliedEnvironmentPath.isEmpty() && m_appliedEnvironmentCleaned) {
        // A panorama the bake had to CLEAN (texels that are no light): the engine is handed the
        // cleaned pixels the viewport is lit by — reading the file itself it would read the NaN
        // or the infinity too, and a path tracer's light table does not survive one.
        snapshot->setEnvironmentPixels(RenderSnapshot::kCleanedEnvironmentImageId, m_appliedEnvironmentCleaned,
                                       m_appliedEnvironmentCleanedWidth, m_appliedEnvironmentCleanedHeight, "environment");
        luminanceScale = m_appliedEnvironmentScale;
    } else if (!m_appliedEnvironmentPath.isEmpty() && QFileInfo::exists(m_appliedEnvironmentPath)) {
        snapshot->environmentFile = QFileInfo(m_appliedEnvironmentPath).absoluteFilePath().toStdString();
        environment.file = snapshot->environmentFile.c_str();
        luminanceScale = m_appliedEnvironmentScale;
    } else {
        if (!m_appliedEnvironmentPath.isEmpty()) {
            // The panorama's FILE HAS GONE since it was baked (moved, or on a drive no longer
            // there): the viewport still shows its bake, and an engine has nothing to read — the
            // render is lit by the studio, and the log says so (once a panorama).
            static QString said;
            if (said != m_appliedEnvironmentPath) {
                said = m_appliedEnvironmentPath;
                qWarning().noquote() << "[render] the environment's panorama is no longer on disk, so a render is lit by the"
                                     << "built-in studio instead:" << m_appliedEnvironmentPath;
            }
        }
        studioEnvironmentPixels(); // (made once: see RenderSnapshot::environmentPixels)
        snapshot->setEnvironmentPixels(RenderSnapshot::kStudioEnvironmentImageId, m_studioEnvironment, m_studioEnvironmentWidth,
                                       m_studioEnvironmentHeight, "studio environment");
    }
    renderEnvironment(lighting, luminanceScale, environment);

    // --- The key light, the floor's shadows, the camera ---
    const renderapi::Light key = renderKeyLight(lighting);
    if (key.strength > 0.0f) {
        snapshot->lights.push_back(key);
    }
    // … and the light objects, every enabled one (the viewport shades with the first few; a
    // render traces them all, shadows included).
    for (const SceneLight& light : live.lights()) {
        if (lightShines(light, m_captureForRender)) { // (the Scene's list: its switches are the effective ones)
            snapshot->lights.push_back(renderLight(light));
        }
    }
    // … and the camera's HEADLAMP (headlamp.h), while the viewport looks through a camera whose
    // headlamp lights the scene: a sun along the line of sight.
    if (live.headlamp().lit) {
        const renderapi::Light lamp = renderHeadlamp(live.headlamp(), headlampToward(m_renderer->camera().view()));
        if (lamp.strength > 0.0f) {
            snapshot->lights.push_back(lamp);
        }
    }
    snapshot->description.floorShadows = lighting.shadowsEnabled ? 1 : 0;
    snapshot->description.floorHeight = 0.0f;
}

std::shared_ptr<RenderSplatLayers> VulkanWindow::captureSplatLayers(int width, int height,
                                                                    const renderapi::Environment& environment, bool floorShadows,
                                                                    const BackdropCapture& backdrop, bool withBackdrop) {
    const bool picture = withBackdrop && (backdrop.working != nullptr || backdrop.color);
    if (!m_renderer || width < 1 || height < 1) {
        return nullptr;
    }
    // (A render's layers: the capture hidden in RENDERS is the one left out — the Scene panel.)
    const SceneRenderDraw forRender(scene());
    if (!scene().hasSplats() && !picture) {
        return nullptr;
    }
    // THE IMAGE BACKDROP: the picture placed and adjusted for this render (scene/backdropimage.h),
    // as display colors, taken back to the radiance (before the exposure) that the composite
    // shows as them — and beside it the render's flat backdrop, as the viewport shows its grey.
    // THE COLOR BACKDROP likewise: its fill at the render's size (composeColorPlate).
    std::vector<float> plate;
    if (picture) {
        const bool  tonemap = backdrop.lighting.tonemap;
        const float exposure = std::max(backdrop.lighting.exposure, 1.0e-4f);
        float       flat[3];
        for (int c = 0; c < 3; ++c) {
            flat[c] = displayEncode(environment.backdropColor[c] * exposure, tonemap);
        }
        const std::vector<float> display =
            backdrop.color ? backdrop::composeColorPlate(backdrop.lighting, width, height, backdrop.frameSaturation)
                           : backdrop::composeBackdropPlate(*backdrop.working, backdrop.lighting, width, height, flat,
                                                            backdrop.frameSaturation);
        plate.resize(display.size());
        parallelFor(height, [&](int y) {
            const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 3u;
            for (std::size_t i = row; i < row + static_cast<std::size_t>(width) * 3u; ++i) {
                plate[i] = displayDecode(display[i], tonemap) / exposure;
            }
        });
    }
    if (!scene().hasSplats()) {
        auto layers = std::make_shared<RenderSplatLayers>();
        layers->width = width;
        layers->height = height;
        layers->backdrop = std::move(plate); // (no splat: the composite lays the render over the picture)
        layers->pictureBackdrop = picture;
        return layers;
    }
    // What lies within this of the floor's plane is the capture's FLOOR: it stays in the plate,
    // where the render's shadows fall on it, and out of the layer laid back over the picture.
    // (A reconstruction's floor is a few centimetres thick; a shoe on it is not the floor.)
    constexpr float kSplatFloorDepth = 0.04f;
    VulkanRenderer::SplatLayers drawn;
    try {
        if (!m_renderer->renderSplatLayers(static_cast<uint32_t>(width), static_cast<uint32_t>(height), floorShadows,
                                           kSplatFloorDepth, drawn)) {
            return nullptr;
        }
    } catch (const std::exception& e) {
        // (Targets of the render's size did not fit on the device, most likely: the render goes
        // without the capture, and says so.)
        qWarning("[render] the Gaussian splat layers could not be drawn at %dx%d: %s", width, height, e.what());
        return nullptr;
    }
    auto layers = std::make_shared<RenderSplatLayers>();
    layers->width = width;
    layers->height = height;
    layers->all = std::move(drawn.all);
    layers->front = std::move(drawn.front);
    if (!plate.empty()) {
        layers->backdrop = std::move(plate); // the picture behind the capture
        layers->pictureBackdrop = true;
        return layers;
    }

    // An ENVIRONMENT backdrop: the panorama as a render draws it behind the scene — along each
    // pixel's own ray, turned as the lighting is, at the backdrop's brightness — so that the
    // capture stands in front of the same backdrop a render without one shows.
    if (environment.backdrop != 0) {
        EnvironmentImage panorama;
        if (environment.file != nullptr && environment.file[0] != '\0') {
            if (std::optional<EnvironmentImage> loaded = loadEnvironmentImage(environment.file)) {
                panorama = std::move(*loaded);
            }
        } else if (m_studioEnvironment && m_studioEnvironmentWidth > 0 && m_studioEnvironmentHeight > 0) {
            panorama.width = m_studioEnvironmentWidth;
            panorama.height = m_studioEnvironmentHeight;
            panorama.pixels = *m_studioEnvironment;
        }
        if (panorama.width > 0 && panorama.height > 0) {
            Camera camera = m_renderer->camera();
            camera.setViewportSize(static_cast<float>(width), static_cast<float>(height));
            const float gain = environment.strength * environment.backdropStrength;
            const float c = std::cos(environment.rotation);
            const float s = std::sin(environment.rotation);
            layers->backdrop.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3u);
            parallelFor(height, [&](int y) {
                float* out = &layers->backdrop[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 3u];
                for (int x = 0; x < width; ++x, out += 3) {
                    // (Four rays a pixel: a panorama's fine detail — a softbox's grid — is
                    // filtered as a render's many samples filter it, not point-sampled.)
                    glm::vec3 radiance(0.0f);
                    for (int sub = 0; sub < 4; ++sub) {
                        const Ray ray = camera.screenPointToRay(static_cast<float>(x) + (sub & 1 ? 0.75f : 0.25f),
                                                                static_cast<float>(y) + (sub & 2 ? 0.75f : 0.25f),
                                                                static_cast<float>(width), static_cast<float>(height));
                        // (camera_ubo.glsl's rotateY: the direction the viewport samples its environment along.)
                        const glm::vec3 d(c * ray.direction.x + s * ray.direction.z, ray.direction.y,
                                          -s * ray.direction.x + c * ray.direction.z);
                        radiance += panorama.sample(d);
                    }
                    radiance *= 0.25f * gain;
                    out[0] = radiance.x;
                    out[1] = radiance.y;
                    out[2] = radiance.z;
                }
            });
        }
    }
    return layers;
}

std::shared_ptr<RenderSceneHolder> VulkanWindow::captureRenderLightingOnly() {
    if (!m_renderer) {
        return nullptr;
    }
    auto snapshot = std::make_shared<RenderSnapshot>();
    captureRenderLighting(*snapshot);
    const LightingSettings& lighting = scene().lightingSettings();
    const QSize             pixels = pixelExtent();
    snapshot->viewSettings.exposure = lighting.exposure;
    snapshot->viewSettings.tonemap = lighting.tonemap;
    snapshot->viewSettings.look = renderLook(); // the camera's white balance and lens, and the post processing
    snapshot->viewSettings.post = m_deferred.post;
    snapshot->viewSettings.width = pixels.width();
    snapshot->viewSettings.height = pixels.height();
    snapshot->description.camera = renderCamera(m_renderer->camera());
    snapshot->link();
    return snapshot;
}

// THE RENDER STAMP: the live scene read as a render would read it, compared with what it was at the
// last reading; a part found changed moves its stamp on. Everything a render reads is here, and a
// little that it does not (the Specular and Rim dials, a Gaussian splat scene's place in a Cartoon
// render): a stamp that moves for nothing costs a render made again, one that does not move when
// it should would grey a button over a picture of another scene.
std::uint64_t VulkanWindow::renderStamp(bool cartoon) {
    if (!m_renderer) {
        return 0;
    }
    RenderStampState& s = m_renderStamp;
    Scene&            live = scene();
    std::vector<RenderStampModel> models;
    models.reserve(live.modelCount());
    for (std::size_t i = 0; i < live.modelCount(); ++i) {
        const Model* model = live.modelAt(i);
        if (model != nullptr && !model->hiddenInRender()) { // (hidden in renders: no part of one)
            models.push_back({model, model->armature().skinVersion(), model->materialRevision(), model->transform()});
        }
    }
    const QSize pixels = pixelExtent();
    // THE POST PROCESSING IS NO PART OF THE SCENE'S STAMP: a finished Cycles render is given
    // other settings without rendering again (RenderSession::relook), so only the camera's share
    // of the look — its white balance, a fisheye's bend — makes such a render stale. A Cartoon
    // picture has its look drawn in by the renderer: the cartoon stamp moves with the post
    // processing (below).
    const CameraLook cameraShare = lookWithPost(m_renderer->cameraLook(), PostSettings());
    const bool       sceneSame = s.read && models == s.models && live.modelsRevision() == s.modelsRevision &&
                           live.lightingSettings() == s.lighting && live.lights() == s.lights &&
                           live.headlamp() == s.headlamp &&
                           m_appliedEnvironmentPath == s.environment && m_appliedEnvironmentScale == s.environmentScale &&
                           m_deferred.backdropImagePath == s.backdrop && m_renderer->frameBackdropShown() == s.backdropShown &&
                           m_renderer->camera().view() == s.view && m_renderer->camera().projection() == s.projection &&
                           m_renderer->camera().aperture() == s.aperture && cameraShare == s.look &&
                           pixels.width() == s.width && pixels.height() == s.height;
    if (!sceneSame) {
        s.models = std::move(models);
        s.modelsRevision = live.modelsRevision();
        s.lighting = live.lightingSettings();
        s.lights = live.lights();
        s.headlamp = live.headlamp();
        s.environment = m_appliedEnvironmentPath;
        s.environmentScale = m_appliedEnvironmentScale;
        s.backdrop = m_deferred.backdropImagePath;
        s.backdropShown = m_renderer->frameBackdropShown();
        s.view = m_renderer->camera().view();
        s.projection = m_renderer->camera().projection();
        s.aperture = m_renderer->camera().aperture();
        s.look = cameraShare;
        s.width = pixels.width();
        s.height = pixels.height();
        ++s.sceneStamp;
    }
    if (!s.read || !(m_deferred.toon == s.toon) || !(m_deferred.post == s.post)) {
        s.toon = m_deferred.toon;
        s.post = m_deferred.post;
        ++s.toonStamp;
    }
    s.read = true;
    // (Two counters in one number: the cartoon settings' in the low bits, the rest's above them.)
    return cartoon ? ((s.sceneStamp << 24) ^ s.toonStamp) : (s.sceneStamp << 24);
}

RenderMaterialContext VulkanWindow::renderMaterialContext(const Model& model, float subsurfaceDial) {
    RenderMaterialContext context;
    context.subsurfaceDial = subsurfaceDial;
    context.translucencyAuthored = ImportFormats::isNativeFigureFile(QString::fromStdString(model.sourcePath()));
    return context;
}

renderapi::Material VulkanWindow::captureZoneMaterial(RenderSnapshot& snapshot, OverlayBake& bake, int modelIndex, int meshIndex,
                                                      const char* name, const RenderMaterialContext& context, bool withOverlays) {
    using renderapi::ColorSpace;
    using renderapi::MapSlot;
    const Mesh& mesh = scene().modelAt(static_cast<std::size_t>(modelIndex))->mesh(static_cast<std::size_t>(meshIndex));

    renderapi::Material material = renderMaterial(mesh.material(), mesh.importedMaterial(), name, context);
    const auto          put = [&](MapSlot slot, int image, int channel) {
        material.maps[static_cast<int>(slot)].image = image;
        material.maps[static_cast<int>(slot)].channel = image >= 0 ? channel : -1;
    };
    // A slot's plain image and the channel its value rides in.
    const auto plainOf = [&](MaterialMap map, int* channel) {
        int        c = 0;
        const auto image = mesh.slotImage(map);
        if (image) {
            c = mesh.slotChannel(map);
        }
        if (channel != nullptr) {
            *channel = c;
        }
        return image;
    };
    // … with the zone's overlays painted in, as a renderer is handed it.
    const auto painted = [&](MaterialMap map, const std::shared_ptr<const DecodedImage>& base, int channel, float scale = 1.0f) {
        if (!withOverlays) {
            return base;
        }
        return overlaid(modelIndex, meshIndex, map, base, channel, bake, scale, /*forRenderer=*/true);
    };
    const std::string label = std::string(name) + ":";

    // Base color (sRGB), and the cutout: its own mask, or the base color image's alpha
    // where the import keeps the shape there (a glTF's alpha mode).
    const auto base = painted(MaterialMap::BaseColor, plainOf(MaterialMap::BaseColor, nullptr), 0);
    const int  baseImage = snapshot.imageOf(base, ColorSpace::SRgb, label + "base color");
    put(MapSlot::BaseColor, baseImage, -1);
    int maskChannel = 0;
    if (const auto mask = plainOf(MaterialMap::Opacity, &maskChannel)) {
        put(MapSlot::Opacity, snapshot.imageOf(mask, ColorSpace::Linear, label + "cutout"), maskChannel);
    } else if (mesh.hasOpacityMask() && baseImage >= 0) {
        put(MapSlot::Opacity, baseImage, 3);
    }

    // Roughness (the overlays' gloss in it) and metalness — where the overlays paint
    // metal, the zone's ABSOLUTE metalness (its Metallic value in the map: the material's
    // own value is then 1, the viewport's rule — see bindSlot).
    int        roughChannel = 0;
    const auto rough = plainOf(MaterialMap::Roughness, &roughChannel);
    const auto glossed = painted(MaterialMap::Roughness, rough, rough ? roughChannel : 0);
    put(MapSlot::Roughness, snapshot.imageOf(glossed, ColorSpace::Linear, label + "roughness"), rough ? roughChannel : 0);
    int  metalChannel = 0;
    auto metal = plainOf(MaterialMap::Metalness, &metalChannel);
    if (withOverlays && !overlaySignature(mesh.material().overlays, MaterialMap::Metalness).empty()) {
        const float value = mesh.material().baseEnabled ? mesh.material().metalness : 0.0f;
        const auto  baked = painted(MaterialMap::Metalness, metal, metal ? metalChannel : 0, value);
        if (baked != metal) {
            metal = baked;
            material.metallic = 1.0f;
        }
    }
    put(MapSlot::Metallic, snapshot.imageOf(metal, ColorSpace::Linear, label + "metalness"), metalChannel);

    // The surface maps: the normal map with the overlays' normals, the bump map with
    // their heights.
    const auto normal = painted(MaterialMap::Normal, plainOf(MaterialMap::Normal, nullptr), 0);
    put(MapSlot::Normal, snapshot.imageOf(normal, ColorSpace::Linear, label + "normal"), -1);
    const auto bump = painted(MaterialMap::Bump, plainOf(MaterialMap::Bump, nullptr), 0);
    put(MapSlot::Bump, snapshot.imageOf(bump, ColorSpace::Linear, label + "bump"), 0);

    // The rest are the zone's own maps, as they are.
    const auto plain = [&](MapSlot slot, MaterialMap map, ColorSpace space, bool color, const char* what) {
        int        channel = 0;
        const auto image = plainOf(map, &channel);
        put(slot, snapshot.imageOf(image, space, label + what), color ? -1 : channel);
    };
    plain(MapSlot::Specular, MaterialMap::SpecularMask, ColorSpace::Linear, false, "specular");
    plain(MapSlot::Emission, MaterialMap::Emission, ColorSpace::SRgb, true, "emission");
    plain(MapSlot::Subsurface, MaterialMap::Translucency, ColorSpace::SRgb, true, "translucency");
    plain(MapSlot::DetailNormal, MaterialMap::PoreDetail, ColorSpace::Linear, true, "detail normal");
    plain(MapSlot::CoatWeight, MaterialMap::CoatWeight, ColorSpace::Linear, false, "coat weight");
    plain(MapSlot::CoatRoughness, MaterialMap::CoatRoughness, ColorSpace::Linear, false, "coat roughness");
    plain(MapSlot::SheenWeight, MaterialMap::SheenWeight, ColorSpace::Linear, false, "sheen weight");
    plain(MapSlot::SheenColor, MaterialMap::SheenColor, ColorSpace::SRgb, true, "sheen color");
    plain(MapSlot::ThinFilmThickness, MaterialMap::ThinFilmThickness, ColorSpace::Linear, false, "thin film");
    plain(MapSlot::TransmissionWeight, MaterialMap::TransmissionWeight, ColorSpace::Linear, false, "transmission");
    return material;
}

bool VulkanWindow::zoneDisplacement(OverlayBake& bake, int modelIndex, int meshIndex, bool withOverlays,
                                    std::shared_ptr<const DecodedImage>& image, int& channel, DisplaceSettings& settings) {
    const Mesh&           mesh = scene().modelAt(static_cast<std::size_t>(modelIndex))->mesh(static_cast<std::size_t>(meshIndex));
    const MaterialParams& m = mesh.material();
    if (!m.displacementEnabled || m.displacementStrength == 0.0f) {
        return false;
    }
    const std::shared_ptr<const DecodedImage> plain = mesh.slotImage(MaterialMap::Displacement);
    channel = plain ? mesh.slotChannel(MaterialMap::Displacement) : 0;
    image = withOverlays ? overlaid(modelIndex, meshIndex, MaterialMap::Displacement, plain, channel, bake, 1.0f, /*forRenderer=*/true) : plain;
    if (!image || image->pixels.empty() || image->width == 0 || image->height == 0) {
        return false; // (no height to read: a strength alone moves nothing)
    }
    settings = DisplaceSettings();
    settings.scale = m.displacementStrength * 0.01f; // centimetres -> the world's metres
    settings.midLevel = m.displacementMidLevel;
    settings.levels = static_cast<int>(std::lround(m.displacementSubdiv));
    if (m.tilingEnabled) { // (Mesh::packGpu's rule: Tiling off = the maps as painted)
        settings.uvTiling = m.uvTiling;
        settings.uvOffset = m.uvOffset;
        settings.uvRotation = glm::radians(m.uvRotation);
    }
    return true;
}

void VulkanWindow::displaceCapturedZones(RenderSnapshot& snapshot, OverlayBake& bake, int modelIndex,
                                         const std::vector<std::pair<std::size_t, int>>& zones) {
    struct Job {
        std::size_t                         geometry = 0;
        int                                 mesh = 0;
        std::shared_ptr<const DecodedImage> image;
        int                                 channel = 0;
        DisplaceSettings                    settings;
    };
    std::vector<Job> jobs;
    for (const auto& [geometry, mesh] : zones) {
        Job job;
        job.geometry = geometry;
        job.mesh = mesh;
        if (zoneDisplacement(bake, modelIndex, mesh, /*withOverlays=*/true, job.image, job.channel, job.settings)) {
            jobs.push_back(std::move(job));
        }
    }
    if (jobs.empty()) {
        return;
    }
    // The places the object's zones share, read before any of them moves: a displaced zone
    // holds a border it shares with another still (meshdisplace.h, step 5).
    SharedPositions shared;
    if (zones.size() > 1) {
        for (const auto& [geometry, mesh] : zones) {
            shared.addMesh(snapshot.geometry[geometry].positions);
        }
    }
    // THE JOBS RUN SIDE BY SIDE. Each displaces ITS OWN zone's mesh (an element of
    // snapshot.geometry — a deque, whose elements never move) by a height image it only reads,
    // and `shared` was filled above, before any of them moves a vertex, and is only read from
    // here on: no job touches what another does, so the meshes come out the same whatever the
    // order, to the last bit. (displaceMesh is mostly serial inside — the weld, the sort of every
    // edge per level — so a figure with displacement on several zones paid their SUM on this, the
    // GUI, thread.) The trace lines are printed afterwards, in the zones' order.
    static const bool            trace = qEnvironmentVariableIsSet("POSESTUDIO_RENDER_TRACE");
    const SharedPositions* const neighbours = zones.size() > 1 ? &shared : nullptr;
    std::vector<DisplaceReport>  reports(jobs.size());
    std::vector<qint64>          elapsed(jobs.size(), 0);
    parallelFor(static_cast<int>(jobs.size()), [&](int j) {
        const Job&    job = jobs[static_cast<std::size_t>(j)];
        QElapsedTimer clock;
        clock.start();
        HeightMap map;
        map.pixels = job.image->pixels.data();
        map.width = static_cast<int>(job.image->width);
        map.height = static_cast<int>(job.image->height);
        map.channel = job.channel;
        reports[static_cast<std::size_t>(j)] = displaceMesh(snapshot.geometry[job.geometry], map, job.settings, neighbours);
        elapsed[static_cast<std::size_t>(j)] = clock.elapsed();
    });
    for (std::size_t j = 0; j < jobs.size(); ++j) {
        const Job&            job = jobs[j];
        const DisplaceReport& report = reports[j];
        if (trace && report.displaced) {
            std::fprintf(stderr,
                         "[render] displaced zone %d of model %d: %d of %d subdivision levels, %zu triangles, %zu vertices (%zu points, "
                         "%zu held on shared borders), map halved %d times, moved up to %.2f mm, in %lld ms\n",
                         job.mesh, modelIndex, report.levels, job.settings.levels, report.triangles, report.vertices, report.points,
                         report.pinned, report.mipLevel, report.maxOffset * 1000.0f, static_cast<long long>(elapsed[j]));
            std::fflush(stderr);
        }
    }
}

std::shared_ptr<RenderSceneHolder> VulkanWindow::captureRenderScene() {
    OverlayBake bake; // (one capture's: the zones of one map share one composite)
    // A FINAL render's capture: what the Scene panel hides in renders is left out (the Rendered
    // viewport mode's captures leave out what it hides in the viewport).
    m_captureForRender = true;
    std::shared_ptr<RenderSceneHolder> captured;
    try {
        captured = captureRenderSceneWith(bake);
    } catch (...) {
        m_captureForRender = false;
        throw;
    }
    m_captureForRender = false;
    return captured;
}

std::shared_ptr<RenderSceneHolder> VulkanWindow::captureRenderSceneWith(OverlayBake& bake) {
    if (!m_renderer) {
        return nullptr;
    }

    Scene&                  live = scene();
    const LightingSettings& lighting = live.lightingSettings();
    auto                    snapshot = std::make_shared<RenderSnapshot>();
    if (bake.kept) {
        bake.beginPass();
    }

    for (std::size_t mi = 0; mi < live.modelCount(); ++mi) {
        Model* model = live.modelAt(mi);
        if (model == nullptr || (m_captureForRender ? model->hiddenInRender() : model->hiddenInViewport())) {
            continue; // (hidden in the Scene panel: in no picture of this kind)
        }
        if (model->splats() != nullptr) {
            ++snapshot->splatScenes;
            continue;
        }
        const RenderMaterialContext context = renderMaterialContext(*model, lighting.subsurface);
        const int modelIndex = static_cast<int>(mi);
        const std::vector<std::uint8_t> boneParts = renderPartOfBones(*model); // (AI Enhance's close-ups)
        std::vector<std::pair<std::size_t, int>> captured; // (its place in snapshot->geometry, the mesh): this model's zones

        for (std::size_t k = 0; k < model->meshCount(); ++k) {
            const Mesh& mesh = model->mesh(k);
            const int   meshIndex = static_cast<int>(k);
            if (mesh.material().hidden) {
                continue; // THE EYE (the Materials tab's list): a hidden material is in no render
            }
            snapshot->geometry.emplace_back();
            if (!model->bakePosedMesh(k, snapshot->geometry.back())) {
                snapshot->geometry.pop_back();
                continue;
            }
            captured.emplace_back(snapshot->geometry.size() - 1, meshIndex);
            snapshot->names.push_back(mesh.name().empty() ? ("Material " + std::to_string(k + 1)) : mesh.name());
            const char* name = snapshot->names.back().c_str();

            const renderapi::Material material =
                captureZoneMaterial(*snapshot, bake, modelIndex, meshIndex, name, context, /*withOverlays=*/true);

            renderapi::Mesh out;
            out.name = name;
            out.material = static_cast<int32_t>(snapshot->materials.size());
            snapshot->materials.push_back(material);
            snapshot->meshes.push_back(out);
            // AI Enhance's close-ups: what each vertex is (a hand's, a foot's), and whether the zone
            // hides what is behind it — not a clear one, not a cut-out card (hair, lashes).
            snapshot->partLabels.push_back(renderPartLabels(mesh, boneParts));
            const bool cutout = material.maps[static_cast<int>(renderapi::MapSlot::Opacity)].image >= 0;
            snapshot->hides.push_back(material.opacity >= 0.5f && material.transmission < 0.5f && !cutout ? 1 : 0);
        }
        // DISPLACEMENT: the zones with a displacement map, subdivided and moved by it — the
        // surface a render traces (the rasterized viewport modes do not displace).
        displaceCapturedZones(*snapshot, bake, modelIndex, captured);
    }

    if (bake.kept) {
        bake.dropUnused(); // (what this capture uses, the snapshot holds too: imageOwners)
    }

    captureRenderLighting(*snapshot); // the environment, the key light, the light objects, the floor
    snapshot->description.camera = renderCamera(m_renderer->camera());

    const QSize pixels = pixelExtent();
    snapshot->viewSettings.exposure = lighting.exposure;
    snapshot->viewSettings.tonemap = lighting.tonemap;
    snapshot->viewSettings.look = renderLook(); // the camera's white balance and lens, and the post processing
    snapshot->viewSettings.post = m_deferred.post;
    snapshot->viewSettings.width = pixels.width();
    snapshot->viewSettings.height = pixels.height();

    snapshot->link();

    // The scene's Gaussian splats: a render composites them from layers this window draws when
    // the render's size is known (captureSplatLayers) — and the IMAGE BACKDROP the same way, the
    // picture as the capture found it (its working image and dials, held by the source), and the
    // COLOR BACKDROP (its dials alone).
    BackdropCapture backdrop;
    if (lighting.backdropMode == kBackdropColor) {
        backdrop.color = true;
        backdrop.lighting = lighting;
        backdrop.frameSaturation = 1.0f; // (an engine's render is no cartoon, whatever mode the viewport shows)
    } else if (m_renderer->frameBackdropShown() || backdropWanted()) {
        backdrop.working = backdropWorkingNow();
        backdrop.lighting = lighting;
        backdrop.frameSaturation = 1.0f; // (an engine's render is no cartoon, whatever mode the viewport shows)
    }
    if (snapshot->splatScenes > 0 || backdrop.working || backdrop.color) {
        const QPointer<VulkanWindow>  self(this);
        const renderapi::Environment  environment = snapshot->description.environment; // (file: the snapshot's string, which the session holds)
        const bool                    floorShadows = snapshot->description.floorShadows != 0;
        snapshot->splatSource = [self, environment, floorShadows, backdrop](int width, int height,
                                                                            bool withBackdrop) -> std::shared_ptr<RenderSplatLayers> {
            return self ? self->captureSplatLayers(width, height, environment, floorShadows, backdrop, withBackdrop) : nullptr;
        };
    }

    // POSESTUDIO_RENDER_TRACE=1: what the engine is handed (traceSnapshot).
    static const bool trace = qEnvironmentVariableIsSet("POSESTUDIO_RENDER_TRACE");
    if (trace) {
        traceSnapshot(snapshot.get());
    }
    return snapshot;
}

// The scripted in-app test's `render` (vulkanwindow_script.cpp; tools/ikscripts/README.md): the
// scene as it stands, captured and rendered to its END through the render engine — the path the
// Render window takes, with a local event loop standing in for the user's wait — and saved.
// Not for the middle of a drag: the loop runs the application's timers too.
void VulkanWindow::scriptRender(const QStringList& words) {
    IkScript& s = *m_script;
    s.renderOk = 0.0;
    s.renderSeconds = 0.0;
    s.renderMean = 0.0;
    s.renderCovered = 0.0;
    s.renderSplats = 0.0;
    s.renderEnhanced = 0.0;
    s.renderEnhanceSeconds = 0.0;
    s.renderEnhanceParts = 0.0;
    s.renderEnhanceCloseups = 0.0;
    s.renderEnhanceTiles = 0.0;
    s.renderEnhanceLoras = 0.0;
    s.renderEnhanceLorasLeftOut = 0.0;
    s.renderEnhanceSeed = -1.0;
    s.renderPlainMean = 0.0;
    s.renderEnhanceDiff = 0.0;
    s.renderEnhanceBackdropDiff = -1.0;
    s.renderBackdropCovered = 0.0;
    s.renderCompare = 0.0;
    s.renderCompareMean = 0.0;
    s.renderCompareDiff = 0.0;
    s.renderCompareCovered = 0.0;
    s.renderImage = QImage();
    // `render <name> cartoon …`: the CARTOON renderer — the viewport's own, no engine
    // (vulkanwindow_toon.cpp).
    for (int i = 2; i < words.size(); ++i) {
        if (words[i].compare(QLatin1String("cartoon"), Qt::CaseInsensitive) == 0) {
            scriptRenderCartoon(words);
            return;
        }
    }
    const auto note = [](const QString& text) { scriptdetail::say("[ikscript]   render: %s\n", qPrintable(text)); };

    const std::shared_ptr<RenderSceneHolder> captured = captureRenderScene();
    if (!captured) {
        note(QStringLiteral("no renderer yet"));
        return;
    }
    QString engineError;
    if (RenderSession::engine(&engineError) == nullptr) {
        note(QStringLiteral("no render engine (%1)").arg(engineError));
        return;
    }

    // <name> [<width> <height>] [<samples>] [<device text>|cpu] [nodenoise] [transparent]
    //        [enhance <strength>] [model=<part of its name or path>] [keepbackdrop|enhancebackdrop]
    //        [lora=<part of its name or path>[@<weight %>]] (twice at most: the two LoRA slots)
    //        [seed=<n>] [wholepass] [aidevice=<the helper's device: Vulkan0, CPU …>] [face|noface]
    //        (nocloseups: no close-up at all; the face's follows unless face / noface says)
    RenderOptions options;
    int enhanceStrength = -1; // (the AI Enhance pass: -1 = none)
    QString enhanceModel;     // (model=: the model the pass runs with; "" = the service's pick)
    QVector<QPair<QString, int>> enhanceLoras; // (lora=: each the words to find it by and its weight)
    bool keepBackdrop = true; // (over an image backdrop: EnhanceSettings::keepBackdrop)
    bool closeups = true;     // (nocloseups: EnhanceSettings::closeups off, and the face's too)
    int  faceWord = -1;       // (face / noface: EnhanceSettings::faceCloseup; -1 = as closeups)
    bool fullResolution = true; // (wholepass: EnhanceSettings::fullResolution off)
    qint64 seed = kDefaultEnhanceSeed; // (seed=: EnhanceSettings::seed)
    QString aiDevice;         // (aidevice=: EnhanceSettings::device; "" = the best there is)
    QString negative;         // (negative=: the negative prompt; underscores read as spaces)
    bool negativeGiven = false;
    options.width = captured->view().width & ~1;
    options.height = captured->view().height & ~1;
    options.samples = 64;
    options.deviceId = RenderSession::defaultDeviceId();
    QVector<int> numbers;
    for (int i = 2; i < words.size(); ++i) {
        bool      isNumber = false;
        const int value = words[i].toInt(&isNumber);
        if (isNumber) {
            numbers.push_back(value);
        } else if (words[i].compare(QLatin1String("enhance"), Qt::CaseInsensitive) == 0) {
            // (Its Strength is the next word: no size and no samples.)
            bool strengthOk = false;
            const int strength = i + 1 < words.size() ? words[i + 1].toInt(&strengthOk) : 0;
            enhanceStrength = strengthOk ? std::clamp(strength, 0, 100) : 50;
            if (strengthOk) {
                ++i;
            }
        } else if (words[i].startsWith(QLatin1String("model="), Qt::CaseInsensitive)) {
            enhanceModel = words[i].mid(6);
        } else if (words[i].startsWith(QLatin1String("lora="), Qt::CaseInsensitive)) {
            // (A LoRA: the words after "=", underscores for spaces, and its weight after an "@".)
            QString     which = words[i].mid(5);
            int         weight = 100;
            const qsizetype at = which.lastIndexOf(QLatin1Char('@'));
            if (at >= 0) {
                bool weightOk = false;
                const int said = which.mid(at + 1).toInt(&weightOk);
                if (weightOk) {
                    weight = std::clamp(said, 0, kMostLoraWeightPercent);
                    which.truncate(at);
                }
            }
            enhanceLoras.push_back({which.replace(QLatin1Char('_'), QLatin1Char(' ')), weight});
        } else if (words[i].startsWith(QLatin1String("aidevice="), Qt::CaseInsensitive)) {
            aiDevice = words[i].mid(9);
        } else if (words[i].compare(QLatin1String("nocloseups"), Qt::CaseInsensitive) == 0) {
            closeups = false;
        } else if (words[i].compare(QLatin1String("face"), Qt::CaseInsensitive) == 0) {
            faceWord = 1;
        } else if (words[i].compare(QLatin1String("noface"), Qt::CaseInsensitive) == 0) {
            faceWord = 0;
        } else if (words[i].compare(QLatin1String("wholepass"), Qt::CaseInsensitive) == 0) {
            fullResolution = false;
        } else if (words[i].startsWith(QLatin1String("seed="), Qt::CaseInsensitive)) {
            bool seedOk = false;
            const qint64 said = words[i].mid(5).toLongLong(&seedOk);
            if (!seedOk) {
                note(QStringLiteral("seed=: '%1' is no whole number").arg(words[i].mid(5)));
                return;
            }
            seed = said;
        } else if (words[i].startsWith(QLatin1String("negative="), Qt::CaseInsensitive)) {
            // (The negative prompt: the word after "=", underscores for spaces.)
            negative = words[i].mid(9).replace(QLatin1Char('_'), QLatin1Char(' '));
            negativeGiven = true;
        } else if (words[i].compare(QLatin1String("keepbackdrop"), Qt::CaseInsensitive) == 0) {
            keepBackdrop = true;
        } else if (words[i].compare(QLatin1String("enhancebackdrop"), Qt::CaseInsensitive) == 0) {
            keepBackdrop = false;
        } else if (words[i].compare(QLatin1String("cpu"), Qt::CaseInsensitive) == 0) {
            options.deviceId.clear();
        } else if (words[i].compare(QLatin1String("nodenoise"), Qt::CaseInsensitive) == 0) {
            options.denoise = false;
        } else if (words[i].compare(QLatin1String("transparent"), Qt::CaseInsensitive) == 0) {
            options.transparent = true;
        } else {
            for (const RenderDevice& device : RenderSession::devices()) {
                if (device.label().contains(words[i], Qt::CaseInsensitive)) {
                    options.deviceId = device.id;
                    break;
                }
            }
        }
    }
    if (numbers.size() >= 2) {
        options.width = numbers[0];
        options.height = numbers[1];
    }
    if (numbers.size() == 1 || numbers.size() >= 3) {
        options.samples = numbers.back();
    }

    RenderSession session;
    QString       error;
    if (enhanceStrength >= 0) {
        // The AI Enhance pass, as the Render window's Render AI makes it: its settings given before
        // the render, the pass asked for once the render has finished (RenderSession::finishRun
        // hands the picture over).
        EnhanceSettings settings;
        settings.strength = enhanceStrength;
        settings.keepBackdrop = keepBackdrop;
        settings.closeups = closeups;
        settings.faceCloseup = faceWord < 0 ? closeups : faceWord == 1;
        settings.fullResolution = fullResolution;
        settings.seed = seed;
        settings.device = aiDevice;
        if (negativeGiven) {
            settings.negativeIsOwn = false;
            settings.negative = negative;
        }
        if (!enhanceModel.isEmpty()) {
            // The first model whose name or file holds the word, as the Render window's Model list
            // has them — read again, and waited for while a file of the folder is still being read
            // (a model's file is probed the first time it is seen: seconds for a real one).
            EnhanceService* service = EnhanceService::instance();
            const auto find = [&]() -> const EnhanceModelChoice* {
                for (const EnhanceModelChoice& choice : service->choices()) {
                    if (choice.name.contains(enhanceModel, Qt::CaseInsensitive)
                        || choice.key.contains(enhanceModel, Qt::CaseInsensitive)) {
                        return &choice;
                    }
                }
                return nullptr;
            };
            service->refresh();
            QElapsedTimer waited;
            waited.start();
            while (find() == nullptr && waited.elapsed() < 120000) {
                QEventLoop loop;
                QTimer tick;
                tick.setSingleShot(true);
                connect(service, &EnhanceService::choicesChanged, &loop, &QEventLoop::quit);
                connect(&tick, &QTimer::timeout, &loop, &QEventLoop::quit);
                tick.start(500);
                loop.exec();
            }
            const EnhanceModelChoice* choice = find();
            if (choice == nullptr) {
                note(QStringLiteral("no AI model's name or file holds \"%1\"").arg(enhanceModel));
                return;
            }
            note(QStringLiteral("AI model %1 (%2, %3)%4")
                     .arg(choice->name, choice->family.isEmpty() ? QStringLiteral("?") : choice->family,
                          choice->ready ? QStringLiteral("ready") : QStringLiteral("not ready"),
                          choice->note.isEmpty() ? QString() : QStringLiteral(": ") + choice->note));
            settings.modelKey = choice->key;
        }
        for (const QPair<QString, int>& wanted : std::as_const(enhanceLoras)) {
            // The first LoRA whose name or file holds the words, as the LoRA pickers list them —
            // waited for as a model is (a LoRA's file is read the first time it is seen).
            EnhanceService* service = EnhanceService::instance();
            const auto find = [&]() -> const EnhanceLoraChoice* {
                for (const EnhanceLoraChoice& lora : service->loras()) {
                    if (lora.name.contains(wanted.first, Qt::CaseInsensitive)
                        || lora.key.contains(wanted.first, Qt::CaseInsensitive)) {
                        return &lora;
                    }
                }
                return nullptr;
            };
            service->refresh();
            QElapsedTimer waited;
            waited.start();
            while ((find() == nullptr || service->probing()) && waited.elapsed() < 120000) {
                QEventLoop loop;
                QTimer tick;
                tick.setSingleShot(true);
                connect(service, &EnhanceService::choicesChanged, &loop, &QEventLoop::quit);
                connect(&tick, &QTimer::timeout, &loop, &QEventLoop::quit);
                tick.start(500);
                loop.exec();
            }
            const EnhanceLoraChoice* lora = find();
            if (lora == nullptr) {
                note(QStringLiteral("no LoRA's name or file holds \"%1\"").arg(wanted.first));
                return;
            }
            const EnhanceLoraFit fit = service->loraFit(lora->key, service->pickChoice(settings.modelKey));
            note(QStringLiteral("LoRA %1 at %2 %%3").arg(lora->name).arg(wanted.second)
                     .arg(fit.note.isEmpty() ? QString() : QStringLiteral(" (") + fit.note + QStringLiteral(")")));
            settings.loras.push_back({lora->key, wanted.second});
        }
        session.enhanceStage()->setSettings(settings);
    }
    if (!session.start(captured, options, &error)) {
        note(QStringLiteral("could not start (%1)").arg(error));
        return;
    }
    session.waitUntilEnded();

    const renderapi::Status& status = session.status();
    s.renderSeconds = status.seconds;
    if (status.state != renderapi::State::Finished || !session.hasImage()) {
        note(QStringLiteral("did not finish (state %1) %2").arg(static_cast<int>(status.state)).arg(QString::fromUtf8(status.error)));
        return;
    }
    if (EnhanceStage* stage = enhanceStrength >= 0 ? session.existingEnhanceStage() : nullptr) {
        // The pass runs on from the event loop; the script waits for it (the first run of a
        // helper loads its model: seconds; the stand-in helper's, a moment).
        stage->run();
        if (stage->running()) {
            QEventLoop loop;
            QTimer giveUp;
            giveUp.setSingleShot(true);
            connect(stage, &EnhanceStage::stateChanged, &loop, [&loop, stage] {
                if (!stage->running()) {
                    loop.quit();
                }
            });
            connect(&giveUp, &QTimer::timeout, &loop, &QEventLoop::quit);
            giveUp.start(600000);
            loop.exec();
        }
        s.renderEnhanced = stage->showsEnhanced() ? 1.0 : 0.0;
        s.renderEnhanceSeconds = stage->seconds();
        s.renderEnhanceParts = stage->parts();
        s.renderEnhanceCloseups = stage->closeupsMade();
        s.renderEnhanceTiles = stage->tilesMade();
        s.renderEnhanceLoras = stage->enhancedLoras().size();
        s.renderEnhanceLorasLeftOut = stage->leftOutLoras().size();
        s.renderEnhanceSeed = stage->enhancedSeed();
        const EnhanceMemoryPlan fit = EnhanceService::instance() != nullptr ? EnhanceService::instance()->lastFit() : EnhanceMemoryPlan();
        if (!fit.device.name.isEmpty()) {
            note(QStringLiteral("AI Enhance ran on %1 (%2)%3")
                     .arg(fit.device.name, fit.device.description,
                          fit.capGiB > 0.0 ? QStringLiteral(", capped at %1 GiB").arg(fit.capGiB) : QString()));
        }
        for (const QString& gone : stage->leftOutLoras()) {
            note(QStringLiteral("AI Enhance left a LoRA out: %1").arg(gone));
        }
        note(QStringLiteral("AI Enhance: %1 hands, feet and faces in view, %2 close-ups, %3 tiles")
                 .arg(stage->parts())
                 .arg(stage->closeupsMade())
                 .arg(stage->tilesMade()));
        note(QStringLiteral("AI Enhance at %1: state %2, %3 s%4")
                 .arg(stage->settings().strength)
                 .arg(static_cast<int>(stage->state()))
                 .arg(stage->seconds(), 0, 'f', 2)
                 .arg(stage->message().isEmpty() ? QString() : QStringLiteral(" (") + stage->message() + QStringLiteral(")")));
    }
    QDir(s.outDir).mkpath(QStringLiteral("render"));
    const QString path = s.runPath(QStringLiteral("render/") + words[1] + QStringLiteral(".png"));
    if (!session.save(path, &error)) {
        note(QStringLiteral("could not save %1 (%2)").arg(path, error));
        return;
    }
    if (s.renderEnhanced > 0.0) {
        // The render's own picture beside the pass's, and how far apart they are.
        const QImage& plain = session.plainImage();
        plain.save(s.runPath(QStringLiteral("render/") + words[1] + QStringLiteral("_plain.png")));
        const QImage shown = session.image().convertToFormat(QImage::Format_RGBA8888);
        const QImage own = plain.convertToFormat(QImage::Format_RGBA8888);
        double plainSum = 0.0;
        double diffSum = 0.0;
        for (int y = 0; y < own.height(); ++y) {
            const uchar* a = own.constScanLine(y);
            const uchar* b = shown.constScanLine(y);
            for (int x = 0; x < own.width() * 4; x += 4) {
                for (int c = 0; c < 3; ++c) {
                    plainSum += a[x + c];
                    diffSum += std::abs(static_cast<int>(a[x + c]) - static_cast<int>(b[x + c]));
                }
            }
        }
        const double samples = 3.0 * static_cast<double>(own.width()) * own.height();
        s.renderPlainMean = plainSum / samples;
        s.renderEnhanceDiff = diffSum / samples;
        // Over an image backdrop: the same, over the backdrop alone (where the render covers
        // nothing) — 0 when the pass kept it as it was.
        const QImage& coverage = session.backdropCoverage();
        if (coverage.size() == own.size()) {
            double  backdropDiff = 0.0;
            qint64  backdropPixels = 0;
            for (int y = 0; y < own.height(); ++y) {
                const uchar* a = own.constScanLine(y);
                const uchar* b = shown.constScanLine(y);
                const uchar* m = coverage.constScanLine(y);
                for (int x = 0; x < own.width(); ++x) {
                    if (m[x] != 0) {
                        continue;
                    }
                    ++backdropPixels;
                    for (int c = 0; c < 3; ++c) {
                        backdropDiff += std::abs(static_cast<int>(a[4 * x + c]) - static_cast<int>(b[4 * x + c]));
                    }
                }
            }
            s.renderEnhanceBackdropDiff = backdropPixels > 0 ? backdropDiff / (3.0 * static_cast<double>(backdropPixels)) : 0.0;
        }
    }
    {
        const QImage& coverage = session.backdropCoverage();
        if (!coverage.isNull()) {
            qint64 covered = 0;
            for (int y = 0; y < coverage.height(); ++y) {
                const uchar* m = coverage.constScanLine(y);
                for (int x = 0; x < coverage.width(); ++x) {
                    covered += m[x] > 127 ? 1 : 0;
                }
            }
            s.renderBackdropCovered = static_cast<double>(covered) / (static_cast<double>(coverage.width()) * coverage.height());
        }
    }
    // The picture in two numbers: its mean display value, and how much of it is not the backdrop
    // (the top-left corner's color, within a few levels).
    const QImage& image = session.image();
    const QRgb    corner = image.pixel(0, 0);
    double        sum = 0.0;
    qint64        covered = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QRgb p = image.pixel(x, y);
            sum += (qRed(p) + qGreen(p) + qBlue(p)) / 3.0;
            if (qAbs(qRed(p) - qRed(corner)) + qAbs(qGreen(p) - qGreen(corner)) + qAbs(qBlue(p) - qBlue(corner)) > 12) {
                ++covered;
            }
        }
    }
    const double pixels = static_cast<double>(image.width()) * image.height();
    s.renderOk = 1.0;
    s.renderMean = sum / pixels;
    s.renderCovered = 100.0 * static_cast<double>(covered) / pixels;
    s.renderSplats = session.compositesSplats() ? 1.0 : 0.0;
    s.renderImage = image.copy();
    note(QStringLiteral("%1 x %2, %3 samples on %4: %5 s, mean %6, covered %7 % -> %8")
             .arg(session.options().width) // (the size rendered: a session bounds what it is asked)
             .arg(session.options().height)
             .arg(options.samples)
             .arg(options.deviceId.isEmpty() ? QStringLiteral("the CPU") : options.deviceId)
             .arg(status.seconds, 0, 'f', 1)
             .arg(s.renderMean, 0, 'f', 1)
             .arg(s.renderCovered, 0, 'f', 1)
             .arg(path));
}

} // namespace pose
