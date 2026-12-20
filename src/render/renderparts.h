// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderparts.h
 * @brief Where a render shows each HAND and FOOT and the FACE, as masks of their own visible flesh —
 *        what the AI Enhance pass's close-ups are laid in by (enhancestage.h).
 *
 * The render's scene is the one frozen for it (renderscene.h): its meshes as posed, in world
 * space, and its camera. The viewport labels each vertex of a figure by the part its skin weights
 * say it is (a hand with its carpals and fingers, a foot with its toes, the head with its face rig:
 * vulkanwindow_render.cpp);
 * here every mesh that hides what is behind it is rasterized through the render's camera with a
 * depth test, so a part's mask is the pixels where that part is the NEAREST surface — a hand
 * behind the hip, or a mug held in front of the palm, is no hand there. Two by two samples a
 * pixel, so the mask's edge is the silhouette's coverage.
 *
 * A part that covers too little of the picture (a few pixels), or so much of it that a close-up
 * could not enlarge it (its box over 0.6 of the picture's shorter side), is left out.
 *
 * Qt-free: std containers, the render engine's camera (renderengineapi.h).
 */

#ifndef POSESTUDIO_RENDERPARTS_H
#define POSESTUDIO_RENDERPARTS_H

#include "renderengineapi.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace pose {

/// What a vertex is to the close-ups (RenderPartMesh::labels).
enum RenderPartLabel : std::uint8_t {
    kRenderPartNone = 0,
    kRenderPartLeftHand,
    kRenderPartRightHand,
    kRenderPartLeftFoot,
    kRenderPartRightFoot,
    kRenderPartFace,   ///< the head with its face rig (its skin; the eyes' opaque surfaces; never the hair cards)
    kRenderPartLabels, ///< (how many labels there are)
};

/// Whether @p label is a hand's.
inline bool renderPartIsHand(int label) { return label == kRenderPartLeftHand || label == kRenderPartRightHand; }
/// Whether @p label is a foot's.
inline bool renderPartIsFoot(int label) { return label == kRenderPartLeftFoot || label == kRenderPartRightFoot; }
/// Whether @p label is the face's.
inline bool renderPartIsFace(int label) { return label == kRenderPartFace; }

/// One mesh of the render's scene as the masks read it. Pointers borrowed for the call.
struct RenderPartMesh {
    const float*         positions = nullptr; ///< x, y, z a vertex, world space (metres)
    std::size_t          vertexCount = 0;
    const std::uint32_t* indices = nullptr;   ///< three a triangle
    std::size_t          indexCount = 0;
    const std::uint8_t*  labels = nullptr;    ///< a RenderPartLabel a vertex; null: no part
    bool                 hides = true;        ///< it hides what is behind it (opaque); a clear or cut-out mesh does not
};

/// A hand, a foot or the face as the render shows it.
struct RenderPart {
    int label = kRenderPartNone; ///< a RenderPartLabel
    int x = 0;                   ///< its box in the picture, pixels (row 0 the top)
    int y = 0;
    int width = 0;
    int height = 0;
    /// width × height bytes, row by row: how much of each pixel is this part's flesh, seen (255
    /// all of it). Not feathered.
    std::vector<std::uint8_t> mask;
    int pixels = 0; ///< the mask's sum in whole pixels
};

/// The parts @p meshes show through @p camera in a picture of @p width × @p height pixels, by
/// label (a part not seen is left out). The camera is read as the render engine reads it: the
/// vertical field of view over the picture's height, or orthographic over orthoHeight.
std::vector<RenderPart> findRenderParts(const std::vector<RenderPartMesh>& meshes, const renderapi::Camera& camera,
                                        int width, int height);

} // namespace pose

#endif // POSESTUDIO_RENDERPARTS_H
