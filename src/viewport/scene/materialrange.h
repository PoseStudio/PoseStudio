// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file materialrange.h
 * @brief hold(): one value of a material or an overlay held to the range it can take — the one
 *        helper materialparams.cpp (clampMaterialParams) and materialoverlay.cpp
 *        (clampMaterialOverlay) share. Private to those two files. Qt-free.
 */

#ifndef MATERIALRANGE_H
#define MATERIALRANGE_H

namespace pose {

/// @p v held to [lo, hi]: itself, bit for bit, when it is inside; lo when it is no number.
inline void hold(float& v, float lo, float hi) {
    v = !(v >= lo) ? lo : v > hi ? hi : v;
}

} // namespace pose

#endif // MATERIALRANGE_H
