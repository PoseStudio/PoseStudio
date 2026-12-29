// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file colorlut.h
 * @brief A COLOR LUT — a color grading look-up table read from a `.cube` file — and the cache
 *        the picture's look reads them through (cameralook.h, the Post Processing tab's Color
 *        LUT).
 *
 * A LUT says, for a lattice of colors, what each becomes; a color between lattice points is
 * blended from the eight round it. It is applied to the picture AS IT IS SHOWN (display values,
 * 0..1 — after the tone map), which is what a "look" LUT made for an ordinary display expects.
 *
 * THE FILE is the `.cube` text format nearly every grading tool writes: `LUT_3D_SIZE n` and then
 * n x n x n lines of three numbers, red changing fastest; optional `TITLE`, `DOMAIN_MIN`,
 * `DOMAIN_MAX` (the input range the lattice spans: 0..1 unless said) and `#` comments. A 1D LUT
 * (`LUT_1D_SIZE n`: one curve per channel) is read too, as the 3D table it stands for. A table
 * larger than kColorLutMostSize a side is resampled to that size (the viewport keeps a LUT as a
 * texture).
 *
 * Qt-free (std + GLM).
 */

#ifndef COLORLUT_H
#define COLORLUT_H

#include <glm/vec3.hpp>

#include <memory>
#include <string>
#include <vector>

namespace pose {

inline constexpr int kColorLutMostSize = 65;  ///< lattice points a side, at most (larger files are resampled)
inline constexpr int kColorLutLeastSize = 2;

struct ColorLut {
    int                size = 0; ///< lattice points a side
    std::vector<float> rgb;      ///< size^3 x 3 floats, red fastest, then green, then blue; display values 0..1
    std::string        title;    ///< the file's TITLE, if it has one

    bool empty() const { return size < kColorLutLeastSize || rgb.empty(); }
    /// What the display color @p e (each channel held to 0..1) becomes: the eight lattice points
    /// round it, blended.
    glm::vec3 at(const glm::vec3& e) const;
};

/// Reads the text of a `.cube` file into @p lut. False — with @p error saying what is wrong and
/// on which line — for anything that is no such table: no size, a size out of range, too few or
/// too many rows, a row that is not three numbers, a number that is not finite.
bool readColorLut(const std::string& text, ColorLut& lut, std::string& error);

/// The LUT in the file @p pathUtf8, read once and kept (read again when the file's size or date
/// changes). Null — with @p error, if given, saying why — for a file that is not there or is no
/// LUT; that verdict is kept too, until the file changes. Safe from any thread.
std::shared_ptr<const ColorLut> colorLutFor(const std::string& pathUtf8, std::string* error = nullptr);

/// An identity LUT of @p size points a side (what a color goes in as, it comes out as): for
/// tests, and as the base a LUT is made from.
ColorLut identityColorLut(int size);

/// @p lut as `.cube` text (the format readColorLut reads).
std::string colorLutText(const ColorLut& lut);

} // namespace pose

#endif // COLORLUT_H
