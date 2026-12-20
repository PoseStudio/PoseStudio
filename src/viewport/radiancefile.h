// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file radiancefile.h
 * @brief A Radiance .hdr panorama read as the render engine reads the same file.
 *
 * The viewport decodes a .hdr with stb_image; Cycles is handed the FILE and decodes it with
 * OpenImageIO. The two must agree, or a render is lit and backed by a panorama a little brighter
 * than the one the viewport shows and normalized by. They are not the same by default: an RGBE
 * texel is a mantissa m (0..255) and a shared exponent e, and since stb_image 2.31 stb reads it
 * as (m + 0.5) * 2^(e - 136) — Radiance's own convention — where OpenImageIO reads m * 2^(e - 136)
 * (its reader says why: a texel of [0, 1] reads back as [0, 1]). Half a step is 0.2 % of a bright
 * texel and 50 % of a dark one's lowest channel.
 *
 * loadRadianceRgb reads through stb and takes the half step back off, EXACTLY: (m + 0.5) * 2^(e-136)
 * is (2m + 1) * 2^(e - 137), an odd number times a power of two, so the half step is the lowest
 * set bit of the float's significand and clearing it leaves m * 2^(e - 136) to the bit. Whether
 * the stb compiled in adds the half step at all is not assumed: a one-pixel file is decoded once
 * and the correction applies only where it reads (128.5, 64.5, 1.5) for the texel (128, 64, 1)
 * at a scale of one — so an stb that reads the other way, or another way again, is left alone.
 *
 * Implemented in stb_impl.cpp, the translation unit that compiles stb_image.
 */

#pragma once

namespace pose {

/// The panorama at @p path as packed linear RGB floats (*width x *height texels, rows from the
/// top), or nullptr when it cannot be read. A Radiance file is read without the half step;
/// anything else stb_image float-decodes is as stb gives it. Free the result with freeRadiance.
/// @p path is UTF-8.
float* loadRadianceRgb(const char* path, int* width, int* height);

/// Frees what loadRadianceRgb returned (nullptr is fine).
void freeRadiance(float* pixels);

/// Whether the stb_image compiled in reads an RGBE texel with the half step (what
/// loadRadianceRgb then takes back off). For the check tools.
bool radianceDecoderAddsHalfStep();

/// One value of an RGBE texel as stb read it with the half step, without it (exact; see above).
/// Zero stays zero.
float radianceWithoutHalfStep(float value);

} // namespace pose
