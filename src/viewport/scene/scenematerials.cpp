// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file scenematerials.cpp
 * @brief THE MATERIALS TAB's side of the Scene (2026-11-09): the selected object's materials,
 *        which of them are selected, and their values — what the tab shows and what it sets. See
 *        materialparams.h for the contract and mesh.h / model.h for where the values live. (A
 *        "zone" here is one Mesh: one material of its object.)
 */

#include "scene.h"

#include "mesh.h"
#include "model.h"
#include "decodedimage.h" // DecodedImage
#include "ray.h"
#include "vulkancontext.h"

#include <algorithm>
#include <string>

namespace pose {

namespace {

/// Mesh @p mesh of model @p model of @p scene, or null where either index names nothing.
const Mesh* meshAt(const Scene& scene, int model, int mesh) {
    const Model* m = model >= 0 ? scene.modelAt(static_cast<std::size_t>(model)) : nullptr;
    if (m == nullptr || mesh < 0 || static_cast<std::size_t>(mesh) >= m->meshCount()) {
        return nullptr;
    }
    return &m->mesh(static_cast<std::size_t>(mesh));
}

} // namespace

MaterialView Scene::materialView() const {
    MaterialView view;
    const int    sel = selectedModelIndex();
    const Model* model = modelOrNull(sel);
    if (model == nullptr || model->meshCount() == 0) {
        return view; // nothing selected, or a splat scene (no materials to edit)
    }
    view.valid = true;
    view.model = sel;
    // (The Scene panel's name for it once it has one — a renamed model's, a made primitive's —
    // else its file's.)
    view.modelName = model->displayName().empty() ? fileBaseName(model->sourcePath()) : model->displayName();
    const std::size_t count = model->meshCount();
    view.zones.reserve(count);
    view.looks.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const Mesh&        mesh = model->mesh(i);
        const std::string& name = mesh.name();
        view.zones.push_back(name.empty() ? "Material " + std::to_string(i + 1) : name);
        const MaterialParams& p = mesh.material();
        MaterialListLook      look;
        look.hidden = p.hidden;
        look.color = (p.baseEnabled ? p.baseColor : glm::vec3(0.0f)) * mesh.baseMapMean();
        look.metalness = p.baseEnabled ? p.metalness : 0.0f;
        look.roughness = p.roughness;
        view.looks.push_back(look);
    }
    const int zone = selectedZoneIndex();
    view.zone = zone;
    view.selected = selectedZones();
    const Mesh& mesh = model->mesh(static_cast<std::size_t>(zone));
    view.params = mesh.material();
    view.imported = mesh.importedMaterial();
    view.maps = mesh.materialMaps();
    for (int m = 0; m < kMaterialMapCount; ++m) {
        view.mapNames[static_cast<std::size_t>(m)] = mesh.slotLabel(static_cast<MaterialMap>(m));
        view.mapPaths[static_cast<std::size_t>(m)] = mesh.slotPath(static_cast<MaterialMap>(m));
    }
    view.overlayZones = model->overlayZones(static_cast<std::size_t>(zone));
    view.revision = model->materialRevision();
    return view;
}

MaterialViewKey Scene::materialViewKey() const {
    // (The same selection, material and revision materialView() reports: keep the two in step.)
    MaterialViewKey key;
    const int       sel = selectedModelIndex();
    const Model*    model = modelOrNull(sel);
    if (model == nullptr || model->meshCount() == 0) {
        return key;
    }
    const std::size_t count = model->meshCount();
    key.valid = true;
    key.model = sel;
    key.zone = selectedZoneIndex();
    key.zoneCount = count;
    key.revision = model->materialRevision();
    key.selected = selectedZones();
    return key;
}

void Scene::setSelectedZone(int index) {
    m_selectedZones.clear();
    const int    sel = selectedModelIndex();
    const Model* model = modelOrNull(sel);
    if (model == nullptr || index < 0 || static_cast<std::size_t>(index) >= model->meshCount()) {
        m_selectedZone = -1;
        return;
    }
    m_selectedZone = index;
}

void Scene::setSelectedZones(const std::vector<int>& zones, int active) {
    const int    sel = selectedModelIndex();
    const Model* model = modelOrNull(sel);
    m_selectedZones.clear();
    if (model == nullptr || model->meshCount() == 0) {
        m_selectedZone = -1;
        return;
    }
    const int count = static_cast<int>(model->meshCount());
    for (const int zone : zones) {
        if (zone >= 0 && zone < count) {
            m_selectedZones.push_back(zone);
        }
    }
    if (active < 0 || active >= count) {
        active = m_selectedZones.empty() ? 0 : m_selectedZones.front();
    }
    m_selectedZones.push_back(active);
    std::sort(m_selectedZones.begin(), m_selectedZones.end());
    m_selectedZones.erase(std::unique(m_selectedZones.begin(), m_selectedZones.end()), m_selectedZones.end());
    m_selectedZone = active;
    if (m_selectedZones.size() == 1) {
        m_selectedZones.clear(); // (one material is the plain selection: setSelectedZone's)
    }
}

std::vector<int> Scene::selectedZones() const {
    const int    sel = selectedModelIndex();
    const Model* model = modelOrNull(sel);
    if (model == nullptr || model->meshCount() == 0) {
        return {};
    }
    const int        active = selectedZoneIndex();
    const int        count = static_cast<int>(model->meshCount());
    std::vector<int> zones;
    zones.reserve(m_selectedZones.size() + 1);
    for (const int zone : m_selectedZones) {
        if (zone >= 0 && zone < count) {
            zones.push_back(zone);
        }
    }
    if (std::find(zones.begin(), zones.end(), active) == zones.end()) {
        zones.push_back(active);
        std::sort(zones.begin(), zones.end());
    }
    return zones;
}

bool Scene::selectZoneAt(const Ray& ray) {
    const int    sel = selectedModelIndex();
    const Model* model = modelOrNull(sel);
    if (model == nullptr || model->meshCount() == 0) {
        return false;
    }
    float     t = 0.0f;
    glm::vec3 point(0.0f);
    int       bone = -1;
    int       zone = -1;
    if (model->isAttached()) {
        // A HAIR FITTED ONTO A FIGURE is cards, which the skin cast leaves out (see-through): the
        // material of the first triangle of any kind under the click.
        Model::ModelHit hit;
        if (model->pickExact(ray, hit)) {
            zone = hit.mesh;
        }
    } else if (!model->pickSurface(ray, t, point, bone, &zone)) {
        zone = -1;
    }
    if (zone < 0) {
        return false;
    }
    m_selectedZone = zone;
    m_selectedZones.clear();
    return true;
}

bool Scene::setZoneMaterials(const std::vector<int>& zones, const std::vector<MaterialParams>& params) {
    const int sel = selectedModelIndex();
    Model*    model = modelOrNull(sel);
    if (model == nullptr || model->meshCount() == 0) {
        return false;
    }
    bool changed = false;
    for (std::size_t k = 0; k < zones.size() && k < params.size(); ++k) {
        const int zone = zones[k];
        if (zone >= 0 && static_cast<std::size_t>(zone) < model->meshCount()) {
            changed = model->setMeshMaterial(static_cast<std::size_t>(zone), params[k]) || changed;
        }
    }
    syncSmoothing(sel);
    return changed;
}

bool Scene::syncSmoothing(int model) {
    Model* m = modelOrNull(model);
    if (m == nullptr || !m->smoothingPending()) {
        return false;
    }
    // New vertex and index buffers replace ones a frame in flight may still be drawing from.
    vkDeviceWaitIdle(m_context.device());
    return m->applySmoothing();
}

Model* Scene::staleAttachedModel() const {
    for (const auto& model : m_models) {
        if (model && model->occlusionStale()) {
            return model.get();
        }
    }
    return nullptr;
}

Model* Scene::modelOfSerial(std::uint64_t serial) const {
    for (const auto& model : m_models) {
        if (model && model->serial() == serial) {
            return model.get();
        }
    }
    return nullptr;
}

bool Scene::applyOcclusionBake(std::uint64_t serial, const ModelOcclusionBake& bake) {
    Model* model = modelOfSerial(serial);
    if (model == nullptr || !model->occlusionBakeCurrent(bake)) {
        return false;
    }
    vkDeviceWaitIdle(m_context.device()); // (vertex buffers a frame in flight may still draw from)
    return model->applyOcclusionBake(bake);
}

bool Scene::syncAttachedOcclusion() {
    bool any = false;
    for (const auto& model : m_models) {
        if (model && model->occlusionStale()) {
            if (!any) {
                vkDeviceWaitIdle(m_context.device()); // (vertex buffers a frame in flight may still draw from)
            }
            any = model->rebakeOcclusion() || any;
        }
    }
    return any;
}

std::vector<MaterialParams> Scene::captureMaterials(int model) const {
    const Model* m = modelOrNull(model);
    return m != nullptr ? m->captureMaterials() : std::vector<MaterialParams>();
}

void Scene::applyMaterials(int model, const std::vector<MaterialParams>& materials) {
    if (Model* m = modelOrNull(model)) {
        m->applyMaterials(materials);
        syncSmoothing(model);
    }
}

int Scene::selectedZoneIndex() const {
    const int    sel = selectedModelIndex();
    const Model* model = modelOrNull(sel);
    if (model == nullptr || model->meshCount() == 0) {
        return -1;
    }
    return (m_selectedZone >= 0 && static_cast<std::size_t>(m_selectedZone) < model->meshCount()) ? m_selectedZone : 0;
}

std::shared_ptr<const DecodedImage> Scene::meshSlotImage(int model, int mesh, MaterialMap map, bool imported, int* channel) const {
    const Mesh* zone = meshAt(*this, model, mesh);
    if (zone == nullptr) {
        return nullptr;
    }
    if (channel != nullptr) {
        *channel = zone->slotChannel(map, imported);
    }
    return zone->slotImage(map, imported);
}

bool Scene::setMeshTexture(int model, int mesh, MaterialMap map, const std::shared_ptr<const DecodedImage>& plain, int channel,
                           const std::shared_ptr<const DecodedImage>& gpuImage, const std::string& source) {
    Model* m = modelOrNull(model);
    if (m == nullptr || mesh < 0 || static_cast<std::size_t>(mesh) >= m->meshCount()) {
        return false;
    }
    // The mesh's descriptor set may be referenced by a frame in flight: wait it out, as the
    // environment swap and the delete do.
    vkDeviceWaitIdle(m_context.device());
    return m->setMeshTexture(static_cast<std::size_t>(mesh), map, plain, channel, gpuImage, source);
}

namespace {

/// The key of the cartoon map a surface of the given kind is to have under @p options.
ToonMapKey toonKeyFor(ToonMapOptions options, bool eye) {
    options.eye = eye;
    return toonMapKey(options);
}

} // namespace

std::vector<ToonMapOf> Scene::toonMapSources(const ToonMapOptions& options) const {
    const ToonMapKey       keys[2] = {toonKeyFor(options, false), toonKeyFor(options, true)};
    std::vector<ToonMapOf> wanted;
    for (const auto& model : m_models) {
        for (std::size_t i = 0; i < model->meshCount(); ++i) {
            const Mesh&                                mesh = model->mesh(i);
            const std::shared_ptr<const DecodedImage>& source = mesh.toonSource();
            const bool                                 eye = mesh.isEyeSurface();
            if (!source || mesh.toonMapCurrent(keys[eye ? 1 : 0])) {
                continue;
            }
            const bool listed = std::any_of(wanted.begin(), wanted.end(),
                                            [&](const ToonMapOf& w) { return w.source == source && w.eye == eye; });
            if (!listed) {
                // (An eye's map is made with what the model says is where: its iris zone's texels.)
                wanted.push_back(ToonMapOf{source, eye, nullptr, eye ? model->eyePartsOf(source) : ToonEyeParts()});
            }
        }
    }
    return wanted;
}

int Scene::setToonMaps(const std::vector<ToonMapOf>& maps, const ToonMapOptions& options) {
    if (maps.empty()) {
        return 0;
    }
    // The meshes' descriptor sets may be referenced by a frame in flight: wait it out once.
    vkDeviceWaitIdle(m_context.device());
    int taken = 0;
    for (const ToonMapOf& made : maps) {
        const ToonMapKey key = toonKeyFor(options, made.eye);
        for (const auto& model : m_models) {
            taken += model->setToonMap(made.source, made.eye, made.map, key);
        }
    }
    return taken;
}

int Scene::eyeSurfaceCount() const {
    int count = 0;
    for (const auto& model : m_models) {
        count += model->eyeSurfaceCount();
    }
    return count;
}

std::vector<MaterialOverlay> Scene::meshOverlays(int model, int mesh) const {
    const Mesh* zone = meshAt(*this, model, mesh);
    return zone != nullptr ? zone->material().overlays : std::vector<MaterialOverlay>();
}

float Scene::meshMetalness(int model, int mesh) const {
    const Mesh* zone = meshAt(*this, model, mesh);
    return zone != nullptr ? zone->material().metalness : 0.0f;
}

float Scene::meshMetalBaked(int model, int mesh) const {
    const Mesh* zone = meshAt(*this, model, mesh);
    return zone != nullptr ? zone->metalBaked() : -1.0f;
}

void Scene::setMeshMetalBaked(int model, int mesh, float scalar) {
    Model* m = modelOrNull(model);
    if (m != nullptr && mesh >= 0) {
        m->setMeshMetalBaked(static_cast<std::size_t>(mesh), scalar);
    }
}

bool Scene::setMeshOverlays(int model, int mesh, const std::vector<MaterialOverlay>& overlays) {
    Model* m = modelOrNull(model);
    return m != nullptr && mesh >= 0 && m->setMeshOverlays(static_cast<std::size_t>(mesh), overlays);
}

std::string Scene::meshSlotSource(int model, int mesh, MaterialMap map) const {
    const Mesh* zone = meshAt(*this, model, mesh);
    return zone != nullptr ? zone->material().maps[static_cast<std::size_t>(map)].source : std::string();
}

std::vector<int> Scene::overlayZones(int model, int mesh) const {
    const Model* m = modelOrNull(model);
    if (m == nullptr || mesh < 0) {
        return {};
    }
    return m->overlayZones(static_cast<std::size_t>(mesh));
}

bool Scene::resetZoneMaterials(const std::vector<int>& zones) {
    const int sel = selectedModelIndex();
    Model*    model = modelOrNull(sel);
    if (model == nullptr || model->meshCount() == 0) {
        return false;
    }
    bool changed = false;
    for (const int zone : zones) {
        if (zone < 0 || static_cast<std::size_t>(zone) >= model->meshCount()) {
            continue;
        }
        MaterialParams imported = model->mesh(static_cast<std::size_t>(zone)).importedMaterial();
        imported.hidden = model->mesh(static_cast<std::size_t>(zone)).material().hidden; // (the eye stays as it is)
        changed = model->setMeshMaterial(static_cast<std::size_t>(zone), imported) || changed;
    }
    syncSmoothing(sel);
    return changed;
}

} // namespace pose
