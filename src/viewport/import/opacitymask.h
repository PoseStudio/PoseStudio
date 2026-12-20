// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file opacitymask.h
 * @brief What an opacity mask IS: a SHAPE with edges — hair, lashes, a leaf — or a GRADIENT — an
 *        eye's occlusion shadow, a tear line, a faded hem. The renderer cuts a shape along its
 *        edges and blends a gradient (Mesh::isCutoutCard); the occlusion bake lets a shape block
 *        light where it is solid and a gradient none (aobaker.h). Pure std.
 */

#ifndef OPACITYMASK_H
#define OPACITYMASK_H

namespace pose {

struct DecodedImage;

/// Whether an image's ALPHA — an opacity mask — is a gradient and not a shape. Read off a grid of
/// at most 256 x 256 texels: a gradient is mostly neither clear nor solid where it covers at all,
/// AND changes by little from one texel to the next; a strand mask, however fine, jumps. False for
/// a null or a too-small image, and for one that covers almost nothing.
bool maskIsGradient(const DecodedImage* image);

} // namespace pose

#endif // OPACITYMASK_H
