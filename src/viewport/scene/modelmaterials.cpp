// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file modelmaterials.cpp
 * @brief Model's side of THE MATERIALS TAB (a translation unit of Model, see model.h): the
 *        zones' editable materials and their texture slots, the overlays and what is baked for
 *        them, the smoothing by angle, the opaque / see-through partition the edits move meshes
 *        across, the project's material overrides — and the cartoon renderer's per-model
 *        queries that go with a zone's base color map (the eye parts of an eye's map, the
 *        cartoon map's binding).
 *
 * Everything here acts on meshes that exist: construction, the per-frame uploads, the record
 * paths, bounds and picking are model.cpp's. The Scene (scenematerials.cpp) calls these with
 * the device already waited for wherever a texture or a geometry buffer is replaced.
 */

#include "model.h"

#include "modeldata.h"     // DecodedImage: a texture slot's decoded image
#include "smoothnormals.h" // smoothByAngle: a surface smoothed across its zones
#include "tangentgen.h"    // computeTangents, for a smoothed zone's new normals
#include "vertex.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace pose {

// --- THE MATERIALS TAB: the zones' editable materials ---------------------------------------------

void Model::repartitionMeshes() {
    m_opaqueMeshes.clear();
    m_transparentMeshes.clear();
    for (const Mesh& mesh : m_meshes) {
        (mesh.isTransparent() ? m_transparentMeshes : m_opaqueMeshes).push_back(&mesh);
    }
}

std::string Model::zoneKey(std::size_t i) const {
    if (i >= m_meshes.size()) {
        return std::string();
    }
    const std::string& name = m_meshes[i].name();
    return name.empty() ? "#" + std::to_string(i) : name;
}

bool Model::setMeshMaterial(std::size_t i, const MaterialParams& params) {
    if (i >= m_meshes.size()) {
        return false;
    }
    Mesh&      mesh = m_meshes[i];
    const bool wasTransparent = mesh.isTransparent();
    if (!mesh.setMaterial(params)) {
        return false;
    }
    if (mesh.isTransparent() != wasTransparent) {
        repartitionMeshes(); // (the pointers are unchanged; only the lists' membership moves)
    }
    m_ground.setMeshHidden(static_cast<int>(i), mesh.material().hidden); // (a hidden material is under no click)
    ++m_materialRevision;
    return true;
}

int Model::eyeSurfaceCount() const {
    int count = 0;
    for (const Mesh& mesh : m_meshes) {
        count += mesh.isEyeSurface() ? 1 : 0;
    }
    return count;
}

ToonEyeParts Model::eyePartsOf(const std::shared_ptr<const DecodedImage>& source) const {
    ToonEyeParts parts;
    if (!source) {
        return parts;
    }
    const int size = kToonEyePartCells;
    // The white first, the iris over it, the pupil over both: where two zones' triangles share
    // a texel the inner part has it. (The rasterizer and its rules — a tile of its own, the
    // conservative edge — are the cartoon map's: addEyePartTriangle, scene/toonmap.h.)
    for (int part = ToonEyeParts::kWhite; part <= ToonEyeParts::kPupil; ++part) {
        for (const Mesh& mesh : m_meshes) {
            if (!mesh.isEyeSurface() || mesh.eyePart() != part || mesh.toonSource() != source) {
                continue;
            }
            const MaterialParams& material = mesh.material();
            if (material.uvTiling != glm::vec2(1.0f) || material.uvOffset != glm::vec2(0.0f) || material.uvRotation != 0.0f) {
                continue; // (a layout the material moves: its texels are not where its UVs say)
            }
            if (parts.cells.empty()) {
                parts.size = size;
                parts.cells.assign(static_cast<std::size_t>(size) * static_cast<std::size_t>(size), ToonEyeParts::kUnknown);
            }
            const std::vector<Vertex>&   vertices = mesh.cpuVertices();
            const std::vector<uint32_t>& indices = mesh.cpuIndices();
            for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
                if (indices[t] >= vertices.size() || indices[t + 1] >= vertices.size() || indices[t + 2] >= vertices.size()) {
                    continue;
                }
                const glm::vec2& a = vertices[indices[t]].uv;
                const glm::vec2& b = vertices[indices[t + 1]].uv;
                const glm::vec2& c = vertices[indices[t + 2]].uv;
                addEyePartTriangle(parts, static_cast<uint8_t>(part), a.x, a.y, b.x, b.y, c.x, c.y);
            }
        }
    }
    return parts;
}

int Model::setToonMap(const std::shared_ptr<const DecodedImage>& source, bool eye, const std::shared_ptr<const DecodedImage>& map, std::int64_t key) {
    int taken = 0;
    for (Mesh& mesh : m_meshes) {
        if (source && mesh.toonSource() == source && mesh.isEyeSurface() == eye) {
            mesh.setToonMap(source, map, key, &m_slotUploads);
            ++taken;
        }
    }
    return taken;
}

bool Model::setMeshTexture(std::size_t i, MaterialMap map, const std::shared_ptr<const DecodedImage>& plain, int channel,
                           const std::shared_ptr<const DecodedImage>& gpuImage, const std::string& source) {
    if (i >= m_meshes.size()) {
        return false;
    }
    Mesh&      mesh = m_meshes[i];
    const bool wasTransparent = mesh.isTransparent();
    mesh.setSlotImage(map, plain, channel, gpuImage, source, &m_slotUploads);
    if (mesh.isTransparent() != wasTransparent) {
        repartitionMeshes();
    }
    ++m_materialRevision;
    return true;
}

void Model::setMeshMetalBaked(std::size_t i, float scalar) {
    if (i >= m_meshes.size() || m_meshes[i].metalBaked() == scalar) {
        return;
    }
    m_meshes[i].setMetalBaked(scalar);
    ++m_materialRevision;
}

void Model::setMeshNormalFlipBaked(std::size_t i, int flip) {
    if (i < m_meshes.size()) {
        m_meshes[i].setNormalFlipBaked(flip); // (a record: the binding itself changed through setMeshTexture)
    }
}

bool Model::setMeshOverlays(std::size_t i, const std::vector<MaterialOverlay>& overlays) {
    if (i >= m_meshes.size() || !m_meshes[i].setOverlays(overlays)) {
        return false;
    }
    ++m_materialRevision;
    return true;
}

bool Model::smoothingPending() const {
    for (const Mesh& mesh : m_meshes) {
        if (mesh.smoothingPending()) {
            return true;
        }
    }
    return false;
}

bool Model::applySmoothing() {
    if (!smoothingPending()) {
        return false;
    }
    // Every zone that is to be smooth, from its file geometry (kept apart first: the lists below
    // point into the meshes).
    for (Mesh& mesh : m_meshes) {
        if (mesh.material().smoothByAngle) {
            mesh.prepareFileGeometry();
        }
    }
    std::vector<SmoothMesh> zones(m_meshes.size());
    for (std::size_t i = 0; i < m_meshes.size(); ++i) {
        const Mesh& mesh = m_meshes[i];
        zones[i].vertices = &mesh.fileVertices();
        zones[i].indices = &mesh.fileIndices();
        zones[i].smooth = mesh.material().smoothByAngle;
        zones[i].angleDeg = mesh.material().smoothAngle;
    }
    std::vector<SmoothedMesh> smoothed = smoothByAngle(zones);
    static_assert(sizeof(Vertex) == 88, "Vertex is compared bytewise here: no padding");
    bool changed = false;
    for (std::size_t i = 0; i < m_meshes.size(); ++i) {
        Mesh&       mesh = m_meshes[i];
        const float angle = mesh.material().smoothAngle;
        if (!mesh.material().smoothByAngle) {
            if (mesh.smoothingApplied()) {
                mesh.restoreFileGeometry();
                changed = true;
            }
            continue;
        }
        SmoothedMesh& made = smoothed[i];
        if (made.indices.size() != mesh.fileIndices().size()) {
            mesh.markSmoothed(angle); // (nothing to smooth: a mesh with no triangle)
            continue;
        }
        computeTangents(made.vertices, made.indices);
        const bool same = made.indices == mesh.cpuIndices() && made.vertices.size() == mesh.cpuVertices().size() &&
                          std::memcmp(made.vertices.data(), mesh.cpuVertices().data(), made.vertices.size() * sizeof(Vertex)) == 0;
        if (same) {
            mesh.markSmoothed(angle);
        } else {
            mesh.setSmoothedGeometry(std::move(made.vertices), std::move(made.indices), angle);
            changed = true;
        }
    }
    if (changed) {
        ++m_materialRevision;
        m_breastDent.remap(m_meshes, m_correctives); // (THE DENT names its points by vertex index: found again in the rebuilt lists)
        if (!m_attachments.empty()) {
            refreshAttachmentOcclusion(); // (a rebuilt mesh lost the shade of what is fitted onto her: put back where it still holds)
        }
    }
    return changed;
}

std::vector<int> Model::overlayZones(std::size_t i) const {
    std::vector<int> zones;
    if (i >= m_meshes.size()) {
        return zones;
    }
    // The zones painted on mesh i's color map: those IMPORTED with the same base-color image
    // (the decode shares one image between the zones of one map, so identity is the test; the
    // imported image, so a map replaced on the tab does not break the group apart).
    const std::shared_ptr<const DecodedImage> map = m_meshes[i].slotImage(MaterialMap::BaseColor, /*imported=*/true);
    for (std::size_t k = 0; k < m_meshes.size(); ++k) {
        if (k == i || (map && m_meshes[k].slotImage(MaterialMap::BaseColor, /*imported=*/true) == map)) {
            zones.push_back(static_cast<int>(k));
        }
    }
    return zones;
}

std::vector<MaterialParams> Model::captureMaterials() const {
    std::vector<MaterialParams> out;
    out.reserve(m_meshes.size());
    for (const Mesh& mesh : m_meshes) {
        out.push_back(mesh.material());
    }
    return out;
}

void Model::applyMaterials(const std::vector<MaterialParams>& materials) {
    const std::size_t n = std::min(materials.size(), m_meshes.size());
    for (std::size_t i = 0; i < n; ++i) {
        setMeshMaterial(i, materials[i]);
    }
}

std::vector<Model::MaterialOverride> Model::materialOverrides() const {
    std::vector<MaterialOverride> out;
    for (std::size_t i = 0; i < m_meshes.size(); ++i) {
        const Mesh& mesh = m_meshes[i];
        if (mesh.material() == mesh.importedMaterial()) {
            continue;
        }
        MaterialOverride o;
        o.zone = zoneKey(i);
        o.params = mesh.material();
        for (std::size_t j = 0; j < i; ++j) {
            if (zoneKey(j) == o.zone) {
                ++o.occurrence;
            }
        }
        for (int m = 0; m < kMaterialMapCount; ++m) {
            const std::string& now = mesh.material().maps[static_cast<std::size_t>(m)].source;
            if (now != mesh.importedMaterial().maps[static_cast<std::size_t>(m)].source) {
                o.textures.emplace_back(materialMapName(static_cast<MaterialMap>(m)), now);
            }
        }
        out.push_back(std::move(o));
    }
    return out;
}

bool Model::applyMaterialOverride(const std::string& zone, const MaterialParams& params, const std::vector<std::string>* named,
                                  int occurrence) {
    bool any = false;
    for (const std::size_t i : zoneMeshes(zone, occurrence)) {
        // The values the file named, over the zone's own (materialparams.h): what the file
        // says nothing of — a value newer than the file — stays the zone's.
        const MaterialParams next = named != nullptr ? materialWithNamedValues(m_meshes[i].material(), params, *named) : params;
        any = setMeshMaterial(i, next) || any;
    }
    return any;
}

std::vector<std::size_t> Model::zoneMeshes(const std::string& zone, int occurrence) const {
    std::vector<std::size_t> out;
    int                      seen = 0;
    for (std::size_t i = 0; i < m_meshes.size(); ++i) {
        if (zoneKey(i) == zone) {
            if (occurrence < 0 || seen == occurrence) {
                out.push_back(i);
            }
            ++seen;
        }
    }
    return out;
}

} // namespace pose
