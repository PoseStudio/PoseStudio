// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file backdropimage.cpp
 * @brief The image backdrop's placement, adjustments, blur and render plate, and the color
 *        backdrop's fill. See backdropimage.h.
 */

#include "backdropimage.h"

#include "colorcurves.h"
#include "parallelfor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace pose::backdrop {

namespace {

using colorcurves::linearToSrgb;
using colorcurves::srgbToLinear;

/// The 256 sRGB-encoded bytes as linear light: every decode below goes through it.
const std::array<float, 256>& byteToLinear() {
    static const std::array<float, 256> kTable = [] {
        std::array<float, 256> t{};
        for (int i = 0; i < 256; ++i) {
            t[static_cast<std::size_t>(i)] = srgbToLinear(static_cast<float>(i) / 255.0f);
        }
        return t;
    }();
    return kTable;
}

uint8_t linearToByte(float linear) {
    return static_cast<uint8_t>(std::lround(linearToSrgb(linear) * 255.0f));
}

/// A picture as linear-light floats (RGBA, the alpha a share), for the reductions and the blur.
struct LinearImage {
    int                w = 0;
    int                h = 0;
    std::vector<float> px; // RGBA
};

LinearImage toLinear(const DecodedImage& image) {
    const std::array<float, 256>& lut = byteToLinear();
    LinearImage                   out;
    out.w = static_cast<int>(image.width);
    out.h = static_cast<int>(image.height);
    out.px.resize(static_cast<std::size_t>(out.w) * static_cast<std::size_t>(out.h) * 4u);
    parallelFor(out.h, [&](int y) {
        const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(out.w) * 4u;
        for (std::size_t i = row; i < row + static_cast<std::size_t>(out.w) * 4u; i += 4u) {
            out.px[i] = lut[image.pixels[i]];
            out.px[i + 1] = lut[image.pixels[i + 1]];
            out.px[i + 2] = lut[image.pixels[i + 2]];
            out.px[i + 3] = static_cast<float>(image.pixels[i + 3]) / 255.0f;
        }
    });
    return out;
}

/// @p in reduced by @p factor each way: every output texel the mean of a factor × factor block
/// (the last row and column of blocks take what is left).
LinearImage reduce(const LinearImage& in, int factor) {
    if (factor <= 1) {
        return in;
    }
    LinearImage out;
    out.w = std::max(1, (in.w + factor - 1) / factor);
    out.h = std::max(1, (in.h + factor - 1) / factor);
    out.px.assign(static_cast<std::size_t>(out.w) * static_cast<std::size_t>(out.h) * 4u, 0.0f);
    parallelFor(out.h, [&](int oy) {
        const int y0 = oy * factor;
        const int y1 = std::min(in.h, y0 + factor);
        for (int ox = 0; ox < out.w; ++ox) {
            const int x0 = ox * factor;
            const int x1 = std::min(in.w, x0 + factor);
            float     sum[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            for (int y = y0; y < y1; ++y) {
                const float* p = &in.px[(static_cast<std::size_t>(y) * static_cast<std::size_t>(in.w) + static_cast<std::size_t>(x0)) * 4u];
                for (int x = x0; x < x1; ++x, p += 4) {
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                    sum[3] += p[3];
                }
            }
            const float inv = 1.0f / static_cast<float>((y1 - y0) * (x1 - x0));
            float*      o = &out.px[(static_cast<std::size_t>(oy) * static_cast<std::size_t>(out.w) + static_cast<std::size_t>(ox)) * 4u];
            for (int c = 0; c < 4; ++c) {
                o[c] = sum[c] * inv;
            }
        }
    });
    return out;
}

/// A separable Gaussian of @p sigma texels over @p image, its edges clamped (the picture's border
/// runs on as itself: no dark rim).
void gaussian(LinearImage& image, float sigma) {
    const int          radius = std::max(1, static_cast<int>(std::ceil(sigma * 3.0f)));
    std::vector<float> weights(static_cast<std::size_t>(radius) * 2u + 1u);
    float              total = 0.0f;
    for (int i = -radius; i <= radius; ++i) {
        const float w = std::exp(-0.5f * static_cast<float>(i * i) / (sigma * sigma));
        weights[static_cast<std::size_t>(i + radius)] = w;
        total += w;
    }
    for (float& w : weights) {
        w /= total;
    }
    const int          w = image.w;
    const int          h = image.h;
    std::vector<float> across(image.px.size());
    parallelFor(h, [&](int y) {
        const float* in = &image.px[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u];
        float*       out = &across[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u];
        for (int x = 0; x < w; ++x) {
            float sum[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            for (int i = -radius; i <= radius; ++i) {
                const float* p = in + static_cast<std::size_t>(std::clamp(x + i, 0, w - 1)) * 4u;
                const float  k = weights[static_cast<std::size_t>(i + radius)];
                sum[0] += p[0] * k;
                sum[1] += p[1] * k;
                sum[2] += p[2] * k;
                sum[3] += p[3] * k;
            }
            for (int c = 0; c < 4; ++c) {
                out[static_cast<std::size_t>(x) * 4u + static_cast<std::size_t>(c)] = sum[c];
            }
        }
    });
    parallelFor(h, [&](int y) {
        float* out = &image.px[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u];
        for (int x = 0; x < w; ++x) {
            float sum[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            for (int i = -radius; i <= radius; ++i) {
                const int    yy = std::clamp(y + i, 0, h - 1);
                const float* p = &across[(static_cast<std::size_t>(yy) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u];
                const float  k = weights[static_cast<std::size_t>(i + radius)];
                sum[0] += p[0] * k;
                sum[1] += p[1] * k;
                sum[2] += p[2] * k;
                sum[3] += p[3] * k;
            }
            for (int c = 0; c < 4; ++c) {
                out[static_cast<std::size_t>(x) * 4u + static_cast<std::size_t>(c)] = sum[c];
            }
        }
    });
}

DecodedImagePtr toDecoded(const LinearImage& image) {
    auto out = std::make_shared<DecodedImage>();
    out->width = static_cast<uint32_t>(image.w);
    out->height = static_cast<uint32_t>(image.h);
    out->pixels.resize(image.px.size());
    parallelFor(image.h, [&](int y) {
        const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(image.w) * 4u;
        for (std::size_t i = row; i < row + static_cast<std::size_t>(image.w) * 4u; i += 4u) {
            out->pixels[i] = linearToByte(image.px[i]);
            out->pixels[i + 1] = linearToByte(image.px[i + 1]);
            out->pixels[i + 2] = linearToByte(image.px[i + 2]);
            out->pixels[i + 3] = static_cast<uint8_t>(std::lround(std::clamp(image.px[i + 3], 0.0f, 1.0f) * 255.0f));
        }
    });
    return out;
}

} // namespace

Placement placementOf(const LightingSettings& settings, float imageWidth, float imageHeight, float frameWidth,
                      float frameHeight) {
    Placement p;
    if (!(imageWidth > 0.0f) || !(imageHeight > 0.0f) || !(frameWidth > 0.0f) || !(frameHeight > 0.0f)) {
        return p;
    }
    const float frameAspect = frameWidth / frameHeight;
    const float imageAspect = imageWidth / imageHeight;
    float       sx = 1.0f; // how much of the picture's width the frame's width spans
    float       sy = 1.0f;
    switch (std::clamp(settings.backdropImageFit, 0, kBackdropFitCount - 1)) {
    case kBackdropFitFill: // the picture covers the frame: the longer way is cropped
        sx = std::min(1.0f, frameAspect / imageAspect);
        sy = std::min(1.0f, imageAspect / frameAspect);
        break;
    case kBackdropFitFit: // all of the picture in the frame: bars the other way
        sx = std::max(1.0f, frameAspect / imageAspect);
        sy = std::max(1.0f, imageAspect / frameAspect);
        break;
    default: // Stretch: the picture to the frame's shape
        break;
    }
    const float zoom = std::max(settings.backdropImageZoom, 1.0f) / 100.0f;
    sx /= zoom;
    sy /= zoom;
    const float ox = settings.backdropImageOffsetX / 100.0f; // + moves the picture right
    const float oy = settings.backdropImageOffsetY / 100.0f; // + moves it up (frame UVs run down)
    p.scale[0] = sx;
    p.scale[1] = sy;
    p.offset[0] = 0.5f - sx * (0.5f + ox);
    p.offset[1] = 0.5f - sy * (0.5f - oy);
    return p;
}

Adjust adjustOf(const LightingSettings& settings, float frameSaturation) {
    Adjust a;
    a.brightness = std::max(settings.backdropImageBrightness, 0.0f) / 100.0f;
    a.contrast = std::max(settings.backdropImageContrast, 0.0f) / 100.0f;
    a.saturation = std::max(settings.backdropImageSaturation, 0.0f) / 100.0f * std::max(frameSaturation, 0.0f);
    return a;
}

void adjustDisplay(float rgb[3], const Adjust& adjust) {
    // (backdropimage.frag's adjust(): the same three steps in the same order.)
    for (int c = 0; c < 3; ++c) {
        float d = linearToSrgb(srgbToLinear(colorcurves::clamp01(rgb[c])) * adjust.brightness);
        d = colorcurves::clamp01((d - 0.5f) * adjust.contrast + 0.5f);
        rgb[c] = d;
    }
    const float luma = colorcurves::luminance709(rgb[0], rgb[1], rgb[2]);
    for (int c = 0; c < 3; ++c) {
        rgb[c] = colorcurves::clamp01(luma + (rgb[c] - luma) * adjust.saturation);
    }
}

DecodedImagePtr workingImage(const DecodedImagePtr& source, float blurPercent) {
    if (!source || source->width == 0 || source->height == 0) {
        return source;
    }
    const float longer = static_cast<float>(std::max(source->width, source->height));
    const float sigma = std::max(blurPercent, 0.0f) / 100.0f * kBlurFull * longer;
    if (sigma < 0.5f) {
        return source;
    }
    // The reduction does the wide part: by whole blocks of at most half the sigma, so what the
    // Gaussian is left with is two to four texels — wide enough that the sampler's bilinear
    // enlargement back to the frame is smooth, narrow enough to cost nothing.
    const int   factor = std::max(1, static_cast<int>(std::floor(sigma / 2.0f)));
    LinearImage image = reduce(toLinear(*source), factor);
    gaussian(image, sigma / static_cast<float>(factor));
    return toDecoded(image);
}

std::vector<float> composeBackdropPlate(const DecodedImage& working, const LightingSettings& settings, int width,
                                        int height, const float flatDisplay[3], float frameSaturation) {
    std::vector<float> plate(static_cast<std::size_t>(std::max(width, 0)) * static_cast<std::size_t>(std::max(height, 0)) * 3u);
    if (width <= 0 || height <= 0) {
        return plate;
    }
    const Placement place = placementOf(settings, static_cast<float>(working.width), static_cast<float>(working.height),
                                        static_cast<float>(width), static_cast<float>(height));
    const Adjust    adjust = adjustOf(settings, frameSaturation);

    // Reduced where the picture is sampled sparser than its texels (a 4K picture in a smaller
    // render), as the viewport's mip chain reduces it: by the whole factor that leaves a texel
    // at least two thirds of a pixel.
    LinearImage   image = working.width > 0 && working.height > 0 ? toLinear(working) : LinearImage{};
    const float   texelsPerPixel =
        std::max(place.scale[0] * static_cast<float>(image.w) / static_cast<float>(width),
                 place.scale[1] * static_cast<float>(image.h) / static_cast<float>(height));
    const int     factor = std::max(1, static_cast<int>(std::floor(texelsPerPixel / 0.67f)));
    if (factor > 1 && image.w > 0) {
        image = reduce(image, std::min(factor, std::max(image.w, image.h)));
    }
    const int iw = image.w;
    const int ih = image.h;

    parallelFor(height, [&](int y) {
        float*      out = &plate[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 3u];
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(height) * place.scale[1] + place.offset[1];
        for (int x = 0; x < width; ++x, out += 3) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(width) * place.scale[0] + place.offset[0];
            if (iw == 0 || u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) {
                out[0] = flatDisplay[0];
                out[1] = flatDisplay[1];
                out[2] = flatDisplay[2];
                continue;
            }
            // Bilinear in linear light, the texel centres at (i + 0.5) / size, the edges clamped.
            const float fx = std::clamp(u * static_cast<float>(iw) - 0.5f, 0.0f, static_cast<float>(iw - 1));
            const float fy = std::clamp(v * static_cast<float>(ih) - 0.5f, 0.0f, static_cast<float>(ih - 1));
            const int   x0 = static_cast<int>(fx);
            const int   y0 = static_cast<int>(fy);
            const int   x1 = std::min(x0 + 1, iw - 1);
            const int   y1 = std::min(y0 + 1, ih - 1);
            const float tx = fx - static_cast<float>(x0);
            const float ty = fy - static_cast<float>(y0);
            const auto  at = [&](int xx, int yy) {
                return &image.px[(static_cast<std::size_t>(yy) * static_cast<std::size_t>(iw) + static_cast<std::size_t>(xx)) * 4u];
            };
            const float* p00 = at(x0, y0);
            const float* p10 = at(x1, y0);
            const float* p01 = at(x0, y1);
            const float* p11 = at(x1, y1);
            float        rgba[4];
            for (int c = 0; c < 4; ++c) {
                const float top = p00[c] + (p10[c] - p00[c]) * tx;
                const float bottom = p01[c] + (p11[c] - p01[c]) * tx;
                rgba[c] = top + (bottom - top) * ty;
            }
            float rgb[3] = {linearToSrgb(rgba[0]), linearToSrgb(rgba[1]), linearToSrgb(rgba[2])};
            adjustDisplay(rgb, adjust);
            // (A picture with transparency — a PNG cut-out — over the flat backdrop.)
            const float a = colorcurves::clamp01(rgba[3]);
            for (int c = 0; c < 3; ++c) {
                out[c] = flatDisplay[c] + (rgb[c] - flatDisplay[c]) * a;
            }
        }
    });
    return plate;
}

ColorFill colorFillOf(const LightingSettings& settings, float frameWidth, float frameHeight, float frameSaturation) {
    ColorFill f;
    f.kind = std::clamp(settings.backdropColorFill, 0, kBackdropFillCount - 1);
    const float linearA[3] = {settings.backdropColorR, settings.backdropColorG, settings.backdropColorB};
    const float linearB[3] = {settings.backdropColor2R, settings.backdropColor2G, settings.backdropColor2B};
    for (int c = 0; c < 3; ++c) {
        f.a[c] = linearToSrgb(std::max(linearA[c], 0.0f)); // (linearToSrgb clamps at 1)
        f.b[c] = linearToSrgb(std::max(linearB[c], 0.0f));
    }
    // The frame's saturation (a grey cartoon greys its backdrop with it), as adjustDisplay's.
    const float saturation = std::max(frameSaturation, 0.0f);
    if (saturation != 1.0f) {
        for (float* rgb : {f.a, f.b}) {
            const float luma = colorcurves::luminance709(rgb[0], rgb[1], rgb[2]);
            for (int c = 0; c < 3; ++c) {
                rgb[c] = colorcurves::clamp01(luma + (rgb[c] - luma) * saturation);
            }
        }
    }
    const float w = std::max(frameWidth, 1.0f);
    const float h = std::max(frameHeight, 1.0f);
    f.centre[0] = settings.backdropGradientCenterX / 100.0f;
    f.centre[1] = 1.0f - settings.backdropGradientCenterY / 100.0f; // (the dial runs up; frame UVs run down)
    f.start = settings.backdropGradientStart / 100.0f;
    f.end = settings.backdropGradientEnd / 100.0f;
    if (f.kind == kBackdropFillLinear) {
        // The direction in pixels with y DOWN (the angle's 0 is up): (sin a, -cos a). The length
        // is the frame's extent along it, so a centred gradient spans corner to corner.
        const float a = settings.backdropGradientAngle * 3.14159265f / 180.0f;
        const float s = std::sin(a);
        const float c = std::cos(a);
        const float length = std::max(std::abs(w * s) + std::abs(h * c), 1.0f);
        f.axis[0] = w * s / length;
        f.axis[1] = -h * c / length;
    } else if (f.kind == kBackdropFillRadial) {
        // 100 % at the corner farthest from the centre, in pixels (a circle, not an ellipse).
        float most = 0.0f;
        for (const float cx : {0.0f, 1.0f}) {
            for (const float cy : {0.0f, 1.0f}) {
                most = std::max(most, std::hypot((cx - f.centre[0]) * w, (cy - f.centre[1]) * h));
            }
        }
        most = std::max(most, 1.0f);
        f.axis[0] = w / most;
        f.axis[1] = h / most;
    }
    return f;
}

float colorFillShare(const ColorFill& fill, float u, float v) {
    if (fill.kind == kBackdropFillSolid) {
        return 0.0f;
    }
    const float du = u - fill.centre[0];
    const float dv = v - fill.centre[1];
    const float t = fill.kind == kBackdropFillLinear ? du * fill.axis[0] + dv * fill.axis[1] + 0.5f
                                                     : std::hypot(du * fill.axis[0], dv * fill.axis[1]);
    const float span = fill.end - fill.start;
    if (std::abs(span) < 1.0e-4f) { // the stops meet: a hard edge
        return (span >= 0.0f ? t >= fill.start : t < fill.start) ? 1.0f : 0.0f;
    }
    return colorcurves::clamp01((t - fill.start) / span);
}

void colorFillAt(const ColorFill& fill, float u, float v, float rgb[3]) {
    const float share = colorFillShare(fill, u, v);
    for (int c = 0; c < 3; ++c) {
        rgb[c] = fill.a[c] + (fill.b[c] - fill.a[c]) * share;
    }
}

float colorFillDither(int x, int y) {
    // Interleaved gradient noise (Jimenez) at the pixel's centre, as gl_FragCoord gives it: a
    // value in 0..1, here a level's share either way. (backdropimage.frag's dither().)
    const float fx = static_cast<float>(x) + 0.5f;
    const float fy = static_cast<float>(y) + 0.5f;
    const float inner = fx * 0.06711056f + fy * 0.00583715f;
    const float noise = 52.9829189f * (inner - std::floor(inner));
    return ((noise - std::floor(noise)) - 0.5f) / 255.0f;
}

std::vector<float> composeColorPlate(const LightingSettings& settings, int width, int height, float frameSaturation) {
    std::vector<float> plate(static_cast<std::size_t>(std::max(width, 0)) * static_cast<std::size_t>(std::max(height, 0)) * 3u);
    if (width <= 0 || height <= 0) {
        return plate;
    }
    const ColorFill fill = colorFillOf(settings, static_cast<float>(width), static_cast<float>(height), frameSaturation);
    const bool      dithered = fill.kind != kBackdropFillSolid;
    parallelFor(height, [&](int y) {
        float*      out = &plate[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 3u];
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(height);
        for (int x = 0; x < width; ++x, out += 3) {
            colorFillAt(fill, (static_cast<float>(x) + 0.5f) / static_cast<float>(width), v, out);
            if (dithered) {
                const float d = colorFillDither(x, y);
                for (int c = 0; c < 3; ++c) {
                    out[c] = colorcurves::clamp01(out[c] + d);
                }
            }
        }
    });
    return plate;
}

} // namespace pose::backdrop
