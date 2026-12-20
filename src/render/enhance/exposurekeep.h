// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file exposurekeep.h
 * @brief THE EXPOSURE KEEP: the AI pass's picture given back the render's exposure and white
 *        balance, region by region, without a halo at a silhouette and without a ghost where the
 *        pass moved one — its own detail kept.
 *
 * The standard model lifts a picture: a dark render comes back brighter (Milestone 0 measured the
 * dark-skin render's mean going from 80/56/48 to 91/66/53 at the default strength), its hair
 * lighter, its backdrop paler. The user asked for the scene kept as it is. A global colour match
 * would put the mean back and tint the backdrop (the lift is not the same everywhere); a plain
 * low-frequency swap would put the regions back and leave a halo along every silhouette.
 *
 * So the correction is EDGE-AWARE: per channel, the difference render − enhanced is smoothed by a
 * GUIDED FILTER (He, Sun and Tang) — inside a window the correction is a linear function of the
 * guide, so where the guide has an edge (a silhouette, hair against the backdrop) the correction
 * has it too, and nothing bleeds across; where the guide is smooth (skin, the backdrop) the
 * correction is a smooth field and the AI's texture, pores and fine shading pass through
 * untouched. The smoothed difference is ADDED to the enhanced picture in display space (8-bit sRGB
 * values): added in linear light, or multiplied, the same correction amplified the AI's skin
 * highlights to white where it brightened a region.
 *
 * THE GUIDE IS THE ENHANCED PICTURE, AND A MOVED EDGE WEIGHS LITTLE (2026-12-11). The pass does
 * not keep every silhouette where the render has it: at its default strength it redrew a raised
 * forearm a few pixels thicker and further out. Guided by the RENDER, as the keep first was, the
 * filter then painted the render's own silhouette back into the result — a ghost outline beside
 * the arm, dark on one side and pale on the other. The guide is the enhanced picture's luminance
 * now (the correction follows the edges the result HAS), and the local fits are WEIGHTED: a pixel
 * whose difference departs from its window's mean by much more than @c moveTolerance — the band
 * where one picture has the arm and the other the backdrop — counts for little
 * (1 / (1 + (departure / tolerance)^4)), so the correction there is the one its agreeing
 * neighbours ask for. Weighing by the departure, not by the difference itself, leaves an even
 * lift unbiased (every pixel of it departs alike); weighed by the difference, the keep fell short
 * of the render's tone by a level or two wherever the pass had lifted a region strongly. Guided
 * by the enhanced picture alone the ghost went and a soft haze of the old arm's colour stayed; the
 * weights took that too. Chosen by looking (docs/AI_ENHANCE_PLAN.md, "The keep's ghost"):
 * tolerances of 0.04 and 0.06 both clean, 0.1 and up hazy; the tone held within a tenth of a level
 * of the first keep's on six of seven renders.
 *
 * moveTolerance ≤ 0 with guideByRender is the keep as it was first built
 * (POSESTUDIO_ENHANCE_KEEP_AS_FIRST=1 in the stage).
 *
 * Std only (and the worker pool, util/parallelfor.h); the pictures are 8-bit RGBA, straight alpha.
 */

#ifndef POSESTUDIO_EXPOSUREKEEP_H
#define POSESTUDIO_EXPOSUREKEEP_H

#include <cstddef>
#include <cstdint>

namespace pose::enhance {

struct ExposureKeepSettings {
    /// The guided filter's window radius, as a share of the picture's longer side (at least 2
    /// pixels): what counts as a "region" whose tone is the render's.
    double radiusShare = 0.03;
    /// The filter's regularization, in display units squared (0-1 values): an edge whose
    /// contrast's variance in a window is well over this is followed; texture well under it is
    /// smoothed over.
    double epsilon = 0.01;
    /// How much of the correction is applied (1 = all of it).
    double amount = 1.0;
    /// How far (display luminance, 0-1) a pixel's difference may depart from its window's mean
    /// before it counts for little in the fit: a moved edge. ≤ 0: every pixel counts the same.
    double moveTolerance = 0.06;
    /// Guide by the render's luminance (the first keep) instead of the enhanced picture's.
    bool guideByRender = false;
};

/// Writes into @p out (RGBA8, @p width × @p height) the enhanced picture with the render's tone:
/// @p enhanced + a weighted guided filter of (@p render − @p enhanced), per channel, in display
/// values; the alpha is the render's. @p out may be @p enhanced.
void keepExposure(const std::uint8_t* render, std::size_t renderStride, const std::uint8_t* enhanced,
                  std::size_t enhancedStride, std::uint8_t* out, std::size_t outStride, int width, int height,
                  const ExposureKeepSettings& settings = ExposureKeepSettings());

} // namespace pose::enhance

#endif // POSESTUDIO_EXPOSUREKEEP_H
