// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file rendersnapshot.h
 * @brief The viewport's scene, frozen for a render engine: the geometry as posed, the materials,
 *        the images they sample, the camera and the lighting — and the storage behind them.
 *
 * A render runs for seconds to minutes on the engine's own threads while the user goes on
 * posing; it must not read the live scene. VulkanWindow::captureRenderScene copies what a
 * render needs into one of these (the meshes skinned on the CPU as the vertex stage skins them —
 * Model::bakePosedMesh; the decoded images SHARED with the scene, not copied, since a
 * DecodedImage is immutable once a mesh carries it) and the description's pointers point into
 * it. Qt-free: std containers and the scene's own types.
 */

#ifndef RENDERSNAPSHOT_H
#define RENDERSNAPSHOT_H

#include "model.h"       // Model::PosedMesh
#include "decodedimage.h" // DecodedImage
#include "renderscene.h" // RenderSceneHolder

#include <glm/glm.hpp>

#include <deque>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pose {

class RenderSnapshot final : public RenderSceneHolder {
public:
    const renderapi::Scene& scene() const override { return description; }
    View                    view() const override { return viewSettings; }
    int                     skippedSplatScenes() const override { return splatScenes; }
    std::shared_ptr<RenderSplatLayers> splatLayers(int width, int height, bool withBackdrop) override {
        return splatSource ? splatSource(width, height, withBackdrop) : nullptr;
    }
    std::vector<RenderPart> renderParts(int width, int height) const override {
        std::vector<RenderPartMesh> parts;
        parts.reserve(meshes.size());
        bool anyLabel = false;
        for (std::size_t i = 0; i < meshes.size() && i < geometry.size(); ++i) {
            const Model::PosedMesh& g = geometry[i];
            RenderPartMesh m;
            m.positions = g.positions.empty() ? nullptr : &g.positions[0].x;
            m.vertexCount = g.positions.size();
            m.indices = g.indices.data();
            m.indexCount = g.indices.size();
            // (A zone the displacement subdivided has vertices of its own: no labels fit it, and it
            // only hides what is behind it.)
            if (i < partLabels.size() && !partLabels[i].empty() && partLabels[i].size() == g.positions.size()) {
                m.labels = partLabels[i].data();
                anyLabel = true;
            }
            m.hides = i < hides.size() ? hides[i] != 0 : true;
            parts.push_back(m);
        }
        return anyLabel ? findRenderParts(parts, description.camera, width, height) : std::vector<RenderPart>();
    }

    /// THE IMAGE IDS an engine tells images apart by (renderapi::Image::id: the same id and pixel
    /// pointer in a later description is the same image, not loaded again). A scene image's is
    /// its address shifted with its encoding in the low bit (imageOf) — never one of these
    /// three, which name the images that are no DecodedImage: the procedural studio environment
    /// the window keeps for the session, the studio a material's icon is lit by, and a panorama
    /// handed over as its cleaned pixels (VulkanWindow::captureRenderLighting).
    static constexpr std::uint64_t kStudioEnvironmentImageId = 1;
    static constexpr std::uint64_t kIconStudioImageId = 3;
    static constexpr std::uint64_t kCleanedEnvironmentImageId = 5;

    /// An image of the scene as an entry of the description — one per image and encoding, however
    /// many zones sample it. -1 for no image. (Before link(), like everything that fills.)
    int imageOf(const std::shared_ptr<const DecodedImage>& image, renderapi::ColorSpace space, const std::string& label) {
        if (!image || image->pixels.empty() || image->width == 0 || image->height == 0) {
            return -1;
        }
        const std::pair<const DecodedImage*, int> key(image.get(), static_cast<int>(space));
        if (const auto it = imageIndex.find(key); it != imageIndex.end()) {
            return it->second;
        }
        imageOwners.push_back(image);
        names.push_back(label);
        renderapi::Image out;
        out.id = (reinterpret_cast<std::uintptr_t>(image.get()) << 1) | static_cast<std::uintptr_t>(space);
        out.pixels = image->pixels.data();
        out.width = static_cast<int32_t>(image->width);
        out.height = static_cast<int32_t>(image->height);
        out.channels = 4;
        out.format = renderapi::PixelFormat::UInt8;
        out.colorSpace = space;
        out.name = names.back().c_str();
        const int index = static_cast<int>(images.size());
        images.push_back(out);
        imageIndex.emplace(key, index);
        return index;
    }

    /// The environment as PIXELS of the caller's (an equirectangular image of linear RGB floats,
    /// row 0 the +Y pole): held here, entered as an image under @p id — one of the reserved
    /// ids above — and named as the description's environment. Returns the image's index.
    /// (Before link(), like everything that fills.)
    int setEnvironmentPixels(std::uint64_t id, std::shared_ptr<const std::vector<glm::vec3>> pixels, int width, int height,
                             const char* name) {
        environmentPixels = std::move(pixels);
        renderapi::Image image;
        image.id = id;
        image.pixels = environmentPixels->data();
        image.width = width;
        image.height = height;
        image.channels = 3;
        image.format = renderapi::PixelFormat::Float32;
        image.colorSpace = renderapi::ColorSpace::Linear;
        image.name = name;
        const int index = static_cast<int>(images.size());
        description.environment.image = static_cast<int32_t>(index);
        images.push_back(image);
        return index;
    }

    /// Points `description` at the vectors below. Call once, after the last one is filled (a
    /// vector that grows afterwards moves, and the description would point at freed memory).
    void link() {
        for (std::size_t i = 0; i < meshes.size(); ++i) {
            const Model::PosedMesh& g = geometry[i];
            renderapi::Mesh&        m = meshes[i];
            m.positions = g.positions.empty() ? nullptr : &g.positions[0].x;
            m.normals = g.normals.empty() ? nullptr : &g.normals[0].x;
            m.uvs = g.uvs.empty() ? nullptr : &g.uvs[0].x;
            m.tangents = g.tangents.empty() ? nullptr : &g.tangents[0].x;
            m.vertexCount = static_cast<uint32_t>(g.positions.size());
            m.indices = g.indices.data();
            m.indexCount = static_cast<uint32_t>(g.indices.size());
        }
        description.images = images.data();
        description.imageCount = static_cast<uint32_t>(images.size());
        description.materials = materials.data();
        description.materialCount = static_cast<uint32_t>(materials.size());
        description.meshes = meshes.data();
        description.meshCount = static_cast<uint32_t>(meshes.size());
        description.lights = lights.data();
        description.lightCount = static_cast<uint32_t>(lights.size());
    }

    // --- The storage (filled by the window; the description points into it after link()) ---
    std::deque<Model::PosedMesh>                     geometry;    // one per mesh (a deque: elements never move)
    std::deque<std::string>                          names;       // the C strings the description names things by
    std::vector<std::shared_ptr<const DecodedImage>> imageOwners; // the scene's own images, kept alive
    std::map<std::pair<const DecodedImage*, int>, int> imageIndex; // imageOf's table: (image, encoding) -> its entry
    /// The procedural studio's pixels, when no panorama is loaded — SHARED with the window, which
    /// makes them once: an interactive render is handed many descriptions, and pixels at one
    /// address are one image to the engine (loaded once).
    std::shared_ptr<const std::vector<glm::vec3>>    environmentPixels;
    std::string                                      environmentFile;   // … or the panorama's path

    std::vector<renderapi::Image>    images;
    std::vector<renderapi::Material> materials;
    std::vector<renderapi::Mesh>     meshes;
    std::vector<renderapi::Light>    lights; // the key light (a sun), then the scene's light objects
    /// What each mesh's vertices are to AI Enhance's close-ups (a RenderPartLabel each, one list
    /// per mesh: empty for none) and whether the mesh hides what is behind it — renderParts().
    std::deque<std::vector<std::uint8_t>> partLabels;
    std::vector<char>                     hides;
    renderapi::Scene                 description;
    View                             viewSettings;
    int                              splatScenes = 0;
    /// Draws the scene's splats as a render's layers (the window's: captureSplatLayers) — set
    /// when the scene has a splat scene, or an image backdrop.
    std::function<std::shared_ptr<RenderSplatLayers>(int, int, bool)> splatSource;
};

} // namespace pose

#endif // RENDERSNAPSHOT_H
