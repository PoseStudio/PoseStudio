// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file decodedimage.h
 * @brief A decoded texture image as the Qt-free engine holds one: tightly packed RGBA8 pixels
 *        and a size. Pure std.
 *
 * It is part of the import's format-neutral IR (modeldata.h includes this file: every texture
 * slot of a MeshData points at one), and in a header of its own because much of the engine
 * handles IMAGES and nothing else of a model — the overlay compositor, the cartoon map, the
 * material ball, the texture upload cache, the Materials tab's thumbnails. Those include this
 * file, not the whole model IR with its vertex layout.
 *
 * Who makes one: the Qt-facing decode layer (viewport/texturedecode.h), from a file or from
 * bytes embedded in a model; and the engine's own image passes, from another DecodedImage.
 */

#ifndef DECODEDIMAGE_H
#define DECODEDIMAGE_H

#include <cstdint>
#include <memory>
#include <vector>

namespace pose {

/// A decoded, tightly-packed RGBA8 image, shared between the meshes that sample it. Zones of one
/// figure commonly reference the same atlas file (face/lips/ears share the face maps; torso/arms/
/// legs the body maps), so the decode layer produces ONE DecodedImage per unique source (+
/// processing combination — e.g. a baked opacity mask) and every mesh using it points at the same
/// object; the GPU layer keys its texture uploads on the object's identity, so a shared image is
/// also uploaded exactly once per model. Treat as immutable once assigned to a mesh.
struct DecodedImage {
    std::vector<uint8_t> pixels; ///< Tightly-packed RGBA8 (width × height × 4 bytes).
    uint32_t             width  = 0;
    uint32_t             height = 0;
};
using DecodedImagePtr = std::shared_ptr<const DecodedImage>;

} // namespace pose

#endif // DECODEDIMAGE_H
