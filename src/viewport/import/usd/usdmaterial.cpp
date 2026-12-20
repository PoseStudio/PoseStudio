// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file usdmaterial.cpp
 * @brief A USD file's textures and materials. See usdmaterial.h.
 */

#include "usdmaterial.h"

#include "asciilower.h"
#include "materialfill.h"
#include "specgloss.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>

namespace pose {
namespace usd {

namespace {

namespace fs = std::filesystem;
namespace lu = lightusd;
namespace ty = lightusd::tydra;

int channelIndex(ty::UVTexture::Channel c) {
    switch (c) {
    case ty::UVTexture::Channel::G: return 1;
    case ty::UVTexture::Channel::B: return 2;
    case ty::UVTexture::Channel::A: return 3;
    default: return 0;
    }
}

} // namespace

UsdTextures::UsdTextures(const std::string& path, bool usdz, RiggedImportInfo* info) : m_finder(fs::path(path).parent_path()), m_info(info) {
    if (!usdz) {
        return;
    }
    std::string warn, err;
    // (The package is read a SECOND time here, after the stage's own load: the library gives a
    // package's asset table out through this call alone, not from the load it has just made.
    // Once an import.)
    if (!lu::ReadUSDZAssetInfoFromFile(path, &m_asset, &warn, &err)) {
        if (info != nullptr) {
            info->notes.push_back("the USDZ package's asset table could not be read: " + err);
        }
        return;
    }
    m_packaged = true;
    for (const auto& [name, span] : m_asset.asset_map) {
        m_byName.emplace(asciiLower(fs::path(name).filename().string()), name);
    }
}

TextureSource UsdTextures::resolve(const std::string& identifier) {
    TextureSource out;
    if (identifier.empty()) {
        if (m_info != nullptr) {
            ++m_info->missingTextures;
        }
        return out;
    }
    if (m_packaged) {
        auto it = m_asset.asset_map.find(identifier);
        if (it == m_asset.asset_map.end()) {
            const auto byName = m_byName.find(asciiLower(fs::path(identifier).filename().string()));
            if (byName != m_byName.end()) {
                it = m_asset.asset_map.find(byName->second);
            }
        }
        if (it != m_asset.asset_map.end()) {
            // The package's table gives an asset's bytes as where they BEGIN and where they END
            // (lightusd.hh: "byte begin/end in USDZ data"). Read as a begin and a length, an
            // image came with every byte that follows it in the package — and one in the
            // package's second half, whose begin + end runs past the file, was not found at all.
            const auto [begin, end] = it->second;
            const uint8_t* base = m_asset.is_mmaped() ? m_asset.addr : m_asset.data.data();
            const std::size_t total = m_asset.is_mmaped() ? m_asset.size : m_asset.data.size();
            if (base != nullptr && begin < end && end <= total) {
                out.encoded = m_finder.embedded(base + begin, static_cast<std::size_t>(end - begin)); // (one buffer an asset)
                if (m_info != nullptr) {
                    ++m_info->embeddedTextures;
                }
                return out;
            }
        }
        // (not in the package: a USDZ may still refer to a file beside it)
    }
    return m_finder.resolve({identifier}, m_info, identifier);
}

void readUsdMaterial(const ty::RenderScene& scene, int materialId, UsdTextures& textures, RiggedImportInfo* info, bool& notedMaterialX,
                     MeshData& out) {
    const ty::RenderMaterial& m = scene.materials[static_cast<std::size_t>(materialId)];
    if (info != nullptr) {
        ++info->materials;
    }
    out.name = m.name; // the Materials tab's zone name
    const auto textureOf = [&](int tid, int* channel) -> TextureSource {
        if (tid < 0 || static_cast<std::size_t>(tid) >= scene.textures.size()) {
            return TextureSource();
        }
        const ty::UVTexture& t = scene.textures[static_cast<std::size_t>(tid)];
        if (channel != nullptr) {
            *channel = channelIndex(t.connectedOutputChannel);
        }
        if (t.texture_image_id < 0 || static_cast<std::size_t>(t.texture_image_id) >= scene.images.size()) {
            return TextureSource();
        }
        return textures.resolve(scene.images[static_cast<std::size_t>(t.texture_image_id)].asset_identifier);
    };
    if (m.surfaceShader.has_value()) {
        const ty::PreviewSurfaceShader& s = *m.surfaceShader;
        out.baseColor = glm::vec3(s.diffuseColor.value[0], s.diffuseColor.value[1], s.diffuseColor.value[2]); // (linear)
        int diffuseImage = -1;
        if (s.diffuseColor.is_texture()) {
            out.diffuse = textureOf(s.diffuseColor.texture_id, nullptr);
            if (!out.diffuse.empty()) {
                out.baseColor = glm::vec3(1.0f);
                diffuseImage = static_cast<int>(scene.textures[static_cast<std::size_t>(s.diffuseColor.texture_id)].texture_image_id);
            }
        }
        out.roughness = std::max(0.05f, std::min(1.0f, s.roughness.value));
        if (s.roughness.is_texture()) {
            int channel = 0;
            out.roughnessMap = textureOf(s.roughness.texture_id, &channel);
            out.roughnessChannel = channel == 3 ? 0 : channel;
            if (!out.roughnessMap.empty()) {
                out.roughness = 1.0f; // (the map carries it)
            }
        }
        out.lobe1Roughness = out.roughness;
        out.lobe2Roughness = out.roughness;
        out.metalness = std::max(0.0f, std::min(1.0f, s.metallic.value));
        if (s.metallic.is_texture()) {
            // The metalness MAP (the Materials tab, 2026-11-09): read into the parameter
            // image's green channel by the decode layer, whichever channel its output names.
            int channel = 0;
            out.metalnessMap = textureOf(s.metallic.texture_id, &channel);
            out.metalnessChannel = channel == 3 ? 0 : channel;
            if (!out.metalnessMap.empty()) {
                out.metalness = 1.0f; // (the map carries it)
            }
        }
        if (s.useSpecularWorkflow) {
            // THE ONE MATERIAL MODEL (specgloss.h): a preview surface in the SPECULAR
            // workflow gives its reflectance at normal incidence as a color; the standard
            // solve turns it into a metalness (the scalars here, the maps per texel in
            // the decode layer).
            const glm::vec3 specular(s.specularColor.value[0], s.specularColor.value[1], s.specularColor.value[2]);
            const float     glossiness = 1.0f - std::max(0.0f, std::min(1.0f, s.roughness.value));
            // (the scalar solve here where there is no map to bake from, the maps per texel in the
            // decode layer: materialfill.h)
            if (s.specularColor.is_texture()) {
                out.specularColorMap = textureOf(s.specularColor.texture_id, nullptr);
            }
            applySpecGloss(out, out.baseColor, specular, s.specularColor.is_texture() ? glm::vec3(1.0f) : specular, glossiness);
            if (info != nullptr) {
                info->notes.push_back("material '" + out.name + "' converted from the specular workflow to metallic / roughness");
            }
        }
        if (s.normal.is_texture()) {
            out.normal = textureOf(s.normal.texture_id, nullptr);
            out.normalMode = out.normal.empty() ? 0 : 1;
        }
        out.opacity = std::max(0.0f, std::min(1.0f, s.opacity.value));
        if (s.opacity.is_texture()) {
            const int  tid = s.opacity.texture_id;
            const bool fromDiffuse = tid >= 0 && static_cast<std::size_t>(tid) < scene.textures.size() && diffuseImage >= 0 &&
                                     scene.textures[static_cast<std::size_t>(tid)].texture_image_id == diffuseImage &&
                                     scene.textures[static_cast<std::size_t>(tid)].connectedOutputChannel == ty::UVTexture::Channel::A;
            if (fromDiffuse) {
                out.opacityFromDiffuseAlpha = true;
            } else {
                out.opacityMask = textureOf(tid, nullptr);
            }
            out.opacity = 1.0f;
        }
        // The canonical material's further channels a preview surface carries: the
        // emissive color (and its map), the index of refraction, the clearcoat.
        {
            const glm::vec3 e(s.emissiveColor.value[0], s.emissiveColor.value[1], s.emissiveColor.value[2]);
            if (s.emissiveColor.is_texture()) {
                out.emissionMap = textureOf(s.emissiveColor.texture_id, nullptr);
                out.emissionColor = glm::vec3(1.0f);
                out.emission = out.emissionMap.empty() ? 0.0f : 1.0f;
            } else {
                setEmission(out, e, 1.0f);
            }
        }
        out.ior = std::max(1.0f, std::min(3.0f, s.ior.value));
        if (s.clearcoat.value > 0.0f) {
            out.topCoatWeight = std::min(1.0f, s.clearcoat.value);
            out.topCoatRoughness = std::max(0.0f, std::min(1.0f, s.clearcoatRoughness.value));
        }
    } else if (m.openPBRShader.has_value()) {
        const ty::OpenPBRSurfaceShader& s = *m.openPBRShader;
        out.baseColor = glm::vec3(s.base_color.value[0], s.base_color.value[1], s.base_color.value[2]);
        if (s.base_color.is_texture()) {
            out.diffuse = textureOf(s.base_color.texture_id, nullptr);
            if (!out.diffuse.empty()) {
                out.baseColor = glm::vec3(1.0f);
            }
        }
        out.roughness = std::max(0.05f, std::min(1.0f, s.specular_roughness.value));
        out.lobe1Roughness = out.roughness;
        out.lobe2Roughness = out.roughness;
        out.metalness = std::max(0.0f, std::min(1.0f, s.base_metalness.value));
    } else if (info != nullptr && !notedMaterialX) {
        info->notes.push_back("a material without a UsdPreviewSurface (a MaterialX network, say) renders with its color alone");
        notedMaterialX = true;
    }
}

} // namespace usd
} // namespace pose
