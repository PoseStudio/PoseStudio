// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file opacitymask.cpp
 * @brief Implementation of maskIsGradient. See opacitymask.h.
 */

#include "opacitymask.h"

#include "decodedimage.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace pose {

bool maskIsGradient(const DecodedImage* image) {
    if (image == nullptr || image->width < 2 || image->height < 2 ||
        image->pixels.size() < static_cast<std::size_t>(image->width) * image->height * 4u) {
        return false;
    }
    const uint32_t stepX = std::max<uint32_t>(image->width / 256u, 1u);
    const uint32_t stepY = std::max<uint32_t>(image->height / 256u, 1u);
    std::size_t    covered = 0;
    std::size_t    between = 0;
    double         change = 0.0;
    for (uint32_t y = 0; y < image->height; y += stepY) {
        const uint8_t* row = image->pixels.data() + static_cast<std::size_t>(y) * image->width * 4u;
        for (uint32_t x = 0; x + 1 < image->width; x += stepX) {
            const int a = row[static_cast<std::size_t>(x) * 4u + 3u];
            if (a < 8) {
                continue;
            }
            ++covered;
            if (a > 25 && a < 230) {
                ++between;
            }
            change += std::abs(a - static_cast<int>(row[static_cast<std::size_t>(x + 1) * 4u + 3u]));
        }
    }
    if (covered < 16) {
        return false;
    }
    return static_cast<double>(between) > 0.5 * static_cast<double>(covered) && change / static_cast<double>(covered) < 6.0;
}

} // namespace pose
