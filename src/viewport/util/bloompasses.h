// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file bloompasses.h
 * @brief THE BLOOM'S BLUR PASSES, once: how a bloom of a given radius is made of the one
 *        nine-tap blur the bloom chain has. Pure std, like everything in util/.
 *
 * The bloom is a half-resolution picture of the bright light, blurred across and then down by
 * one small kernel (shaders/bloomblur.frag: nine taps, a tap and a half apart). A WIDER bloom
 * cannot simply spread those nine taps further apart: past twice their spacing a bright dot
 * comes out as a row of nine dots. It is made of SEVERAL passes instead — the first as it always
 * was, each later one spread no further than twice what the passes before it have already
 * blurred (so it reads a picture that is smooth at its own spacing), and widths of Gaussian
 * blurs add in squares: passes of scale 1, 2 and s make a blur of scale sqrt(1 + 4 + s²).
 *
 * TWO READERS, which must agree: the viewport's bloom chain (rendering/postprocess.cpp, which
 * runs the blur shader once across and once down per pass) and the processor's bloom of a
 * finished render (scene/cameralook.cpp). It lives in util/ because rendering/ may not include
 * scene/.
 *
 * THE HEIGHT RULE (bloomHeightScale): the kernel is in pixels, so the same bloom is half as wide
 * in a picture twice as large. A radius is therefore meant in pixels of a picture 1080 high, and
 * a taller picture's is scaled up with it — never down: a smaller picture keeps the kernel's own
 * pixels, as the viewport always drew it.
 */

#ifndef BLOOMPASSES_H
#define BLOOMPASSES_H

#include <algorithm>
#include <cmath>

namespace pose {

inline constexpr int   kBloomMostPasses = 5;
inline constexpr float kBloomReferenceHeight = 1080.0f;

/// How much wider than its kernel's own pixels a bloom is drawn in a picture @p height pixels
/// high (the file comment's height rule): 1 up to 1080, in proportion above.
inline float bloomHeightScale(float height) {
    return std::max(height / kBloomReferenceHeight, 1.0f);
}

/// The blur passes of a bloom @p radius times the kernel's own width: their scales into
/// @p scales (the tap spacing of each, as a multiple of the kernel's), their number returned
/// (1 to kBloomMostPasses). A radius of exactly 1 is the one pass at scale 1 the chain always
/// ran; under 1, one narrower pass.
inline int bloomPassScales(float radius, float scales[kBloomMostPasses]) {
    const float wanted = std::isfinite(radius) ? std::max(radius, 0.05f) : 1.0f;
    if (wanted <= 1.0f) {
        scales[0] = wanted;
        return 1;
    }
    int   count = 0;
    float blurred2 = 0.0f; // the square of what the passes so far blur
    scales[count++] = 1.0f;
    blurred2 = 1.0f;
    while (count < kBloomMostPasses) {
        const float left2 = wanted * wanted - blurred2;
        if (left2 <= 1.0e-6f) {
            break;
        }
        const float most = 2.0f * std::sqrt(blurred2);
        const float next = std::min(std::sqrt(left2), most);
        scales[count++] = next;
        blurred2 += next * next;
    }
    return count;
}

} // namespace pose

#endif // BLOOMPASSES_H
