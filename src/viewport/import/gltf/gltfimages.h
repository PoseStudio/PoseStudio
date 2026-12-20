// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file gltfimages.h
 * @brief Where a glTF texture's image comes from: bytes embedded in a buffer view (a GLB, or a
 *        .gltf whose buffer holds it), a base64 data URI, or a file beside the glTF — handed on
 *        ENCODED, as every reader hands its textures on (the Qt layer decodes).
 *        Qt-free (std + cgltf).
 */

#ifndef GLTFIMAGES_H
#define GLTFIMAGES_H

#include "modeldata.h"
#include "riggedimport.h"
#include "texturefinder.h"

#include <cgltf.h>

#include <cstdint>
#include <vector>

namespace pose {
namespace gltf {

/// A base64 data URI's payload (the part after the comma), decoded: characters outside the
/// alphabet (line breaks, spaces) are passed over, and decoding ends at the padding, a closing
/// quote or the string's end.
std::vector<uint8_t> decodeBase64(const char* text);

/// A glTF image: embedded in a buffer view (GLB, or a .gltf whose buffer holds it), a base64 data
/// URI, or a file beside the glTF (its URI percent-decoded), found through the shared finder.
/// Counts the outcome in @p info; an empty source for an image that could not be had.
TextureSource resolveImage(TextureFinder& finder, const cgltf_image* image, RiggedImportInfo* info);

/// The image a texture samples. A texture that only carries a Basis Universal or WebP image
/// through its extension has no image the viewport can decode; WebP decodes when Qt's image
/// formats add-on is present, so it is taken as a fallback.
const cgltf_image* imageOf(const cgltf_texture* texture);

} // namespace gltf
} // namespace pose

#endif // GLTFIMAGES_H
