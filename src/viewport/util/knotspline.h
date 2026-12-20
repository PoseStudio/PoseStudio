// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file knotspline.h
 * @brief A driver formula's SPLINE through its knots, evaluated — the one arithmetic for the two
 *        places that read the native figure format's `spline_…` operations. Pure std.
 *
 * A figure's formulas run a driver (a dial, a joint's angle) through a list of (x, y) knots:
 * `spline_tcb` smoothly, `spline_linear` in straight segments, `spline_constant` in steps. Two
 * evaluators read them, at different times and in different precision, and must read them alike
 * — a control and a corrective written the same way have to come out the same way:
 *
 *   - THE IMPORT's morph walk (import/figure/morphresolver.cpp), once, in double: which shapes
 *     a character's dials add up to;
 *   - THE ENGINE's pose correctives (scene/correctiveset.cpp), every posed frame, in float: how
 *     far a joint's bend has taken each corrective.
 *
 * They had the same lines typed twice, differing in the type and in how narrow a segment counts
 * as two knots at one place. Both are parameters here, so each caller's results are bit for bit
 * what its own copy gave. It lives in util/ because the two share no layer (the importer is a
 * library of its own, and scene/ is not its to include).
 *
 * What is NOT here: the stack programs around the spline (each evaluator has its own operation
 * set), and the corrective GATE's reading of a spline as a step lookup at import
 * (import/figure/correctiveparser.cpp), which is deliberate and its own.
 */

#ifndef KNOTSPLINE_H
#define KNOTSPLINE_H

#include <algorithm>
#include <cstddef>
#include <vector>

namespace pose {

/// How a spline runs between two knots (outside the knots it is flat).
enum class KnotInterpolation {
    Smooth, ///< A Catmull-Rom Hermite, clamped to its segment's end values so that the smoothing
            ///  never overshoots into a wrong-signed result.
    Linear, ///< A straight segment.
    Step,   ///< The earlier knot's value, up to the next knot.
};

/// The spline through @p knots — anything with `x` and `y` members of type Real, ascending in x
/// — at @p x. No knots: 0. One knot, or @p x at or before the first: the first knot's y; at or
/// past the last: the last's. A segment no wider than @p coincidentWidth is two knots at one
/// place and reads the earlier one's y (never a division by nothing).
template <typename Real, typename Knot>
Real evalKnotSpline(const std::vector<Knot>& knots, Real x, KnotInterpolation interpolation, Real coincidentWidth) {
    if (knots.empty()) {
        return Real(0);
    }
    if (knots.size() == 1 || x <= knots.front().x) {
        return knots.front().y;
    }
    if (x >= knots.back().x) {
        return knots.back().y;
    }
    std::size_t i = 0;
    while (i + 1 < knots.size() && x > knots[i + 1].x) {
        ++i;
    }
    const Knot& p1 = knots[i];
    const Knot& p2 = knots[i + 1];
    const Real  h = p2.x - p1.x;
    if (h <= coincidentWidth) {
        return p1.y;
    }
    if (interpolation == KnotInterpolation::Step) {
        return x >= p2.x ? p2.y : p1.y; // a knot's value holds from the knot on
    }
    const Real u = (x - p1.x) / h;
    if (interpolation == KnotInterpolation::Linear) {
        return p1.y + (p2.y - p1.y) * u;
    }
    const Real y0 = (i > 0) ? knots[i - 1].y : p1.y; // one-sided at the ends
    const Real y3 = (i + 2 < knots.size()) ? knots[i + 2].y : p2.y;
    const Real m1 = Real(0.5) * (p2.y - y0);
    const Real m2 = Real(0.5) * (y3 - p1.y);
    const Real u2 = u * u;
    const Real u3 = u2 * u;
    // (The four Hermite basis functions, each times its value, summed in this order: results are
    // compared bit for bit between builds — keep the order.)
    const Real y = (Real(2) * u3 - Real(3) * u2 + Real(1)) * p1.y + (u3 - Real(2) * u2 + u) * m1 + (Real(-2) * u3 + Real(3) * u2) * p2.y +
                   (u3 - u2) * m2;
    return std::clamp(y, std::min(p1.y, p2.y), std::max(p1.y, p2.y));
}

} // namespace pose

#endif // KNOTSPLINE_H
