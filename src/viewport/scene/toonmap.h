// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonmap.h
 * @brief THE CARTOON MAP: a base color map repainted as a cartoonist paints from a photograph —
 *        areas of one color with sharp borders (pure std, no Qt / Vulkan).
 *
 * The cartoon renderer (scene/toonsettings.h) shades every surface in a few flat tones, and a
 * photographed skin map under flat tones is still a photograph: pores, veins, blotches, a soft
 * areola. Reading the map from a coarser level — what the Cartoon Level did at first — takes the
 * detail away and the BORDERS with it: everything goes soft. What a drawing does is the
 * opposite on each count: a subtle change of color is dropped altogether, a marked one is kept
 * and its border drawn hard.
 *
 * That is a decision about the IMAGE — a pixel belongs to the lip or to the skin by what lies
 * around it for some way — so it is made on the image, once per map, here; the shader then reads
 * the cartoon map beside the photographed one and mixes the two by the Cartoon Level (mesh.frag,
 * toonShade). Six attempts at deciding it per fragment in the shader, from a few dozen readings
 * of the mip chain, came before this: ragged contours, lips in shreds, a tattoo's linework turned
 * to haze — a neighbourhood read through mips is a mixture, and a contour drawn per fragment has
 * nothing to keep it smooth.
 *
 * THE FILTER has two halves (toonmapfilter.cpp has each pass's reasoning, and what was tried and
 * thrown out):
 *   - AN EDGE-AVOIDING SMOOTHING, in passes of growing reach: each reading weighs in by how NEAR
 *     ITS COLOR is to the texel's own, so the average is of the texel's own area alone — within
 *     an area everything subtle is averaged away, across a marked border nothing is. A change
 *     too gradual to be a border (skin tone over a hand's width) stays a gradient.
 *   - A BORDER SHARPENING: a texel on the slope between two areas that really differ is moved to
 *     the nearer of the two, so a border that FADES in the photograph — an areola's rim, a lip's
 *     — becomes a step at its middle, and the feature keeps its size. A color that is neither
 *     side's (a third area) and a slope too gentle to be a border are left alone: no false
 *     contours.
 * "Near" and "really differ" are one setting: the Cartoon tab's COLOR MERGE.
 *
 * THREE THINGS A DRAWING DOES BESIDES, the first two read off the map's LOCAL TONE — what a
 * texel's surroundings are at a wide scale with the features in them left out (the skin a brow is
 * drawn on, the white of an eye round its iris; toonmaptone.cpp) — and the third an eye's alone
 * (toonmapeye.cpp):
 *   - BOLD FEATURES: what is clearly darker than its surroundings — an eyebrow, a lash line, a
 *     tattoo, a mole — is darkened further: drawn in. Soft shading (the tone round an eye) is not
 *     "clearly darker" and stays as it is.
 *   - AN EYE'S PAPER IS WHITE: an eye is photographed with a grey, veined, pink-cornered white,
 *     and under flat tones that is a grey eye. The map of an eye surface is divided by its local
 *     tone first, so the white of the eye IS white whatever it was photographed as, and the iris
 *     and pupil keep their color relative to it; and it is merged harder (an iris's fibres go).
 *   - WHAT IS THE IRIS is the MODEL's to say where it can (ToonEyeParts): many figures keep the
 *     iris on an island of the atlas of its own, apart from the white, with no white round it —
 *     there the iris is the lightest thing in sight, and taken for the paper it comes out white
 *     with a pupil in it. Where the model has a zone for the iris, the texels that zone draws
 *     from ARE the iris; only a model with one zone for the whole eyeball is read by its picture.
 *     And the iris's color may be SET (ToonMapOptions::irisCustom), whatever the map paints.
 */

#ifndef TOONMAP_H
#define TOONMAP_H

#include <cstdint>
#include <memory>
#include <vector>

namespace pose {

struct DecodedImage;

/// The longest side a cartoon map is made at: a larger source is reduced first. A cartoon map has
/// no fine detail to lose — its borders are a texel wide at any size — and a quarter of the
/// texels is a quarter of the work and of the graphics memory.
constexpr uint32_t kToonMapMaxSize = 2048;
/// The least ToonMapOptions::maxSize: a preview smaller than this shows nothing of the map.
constexpr uint32_t kToonMapMinSize = 64;

/// What a cartoon map is made with, besides its source image.
struct ToonMapOptions {
    /// The Cartoon tab's Color Merge, 0..1: how different two colors must be to stay apart.
    float colorMerge = 0.35f;
    /// The Cartoon tab's Bold Features, 0..1: how far what is clearly darker than its
    /// surroundings is darkened further (0 = left as painted).
    float boldFeatures = 0.0f;
    /// The map is an EYE's (the surfaces of an eyeball: Mesh::isEyeSurface): its paper is made
    /// white and it is merged harder.
    bool eye = false;
    /// The Cartoon tab's Custom Iris Color: an eye's irises are drawn in irisColor (display
    /// values, 0..1) in place of the color their texture gives them. An eye's map only.
    bool  irisCustom = false;
    float irisColor[3] = {0.25f, 0.5f, 0.8f};
    /// The longest side the map is made at (texels; held to kToonMapMinSize .. kToonMapMaxSize): a
    /// larger source is reduced to it first. Under kToonMapMaxSize the map is a PREVIEW: the
    /// filter's reach is a share of the image, so a map made at a quarter of the size is the same
    /// picture — softer by its fewer texels — in a sixteenth of the work: what a caller may show
    /// while a dial that re-makes the maps is being scrubbed, and replace by the full map (another
    /// key: toonMapKey) once the setting stands (the viewport does: VulkanWindow::syncToonMaps).
    uint32_t maxSize = kToonMapMaxSize;
};

/// WHAT AN EYE'S MAP HOLDS WHERE, as the model itself says: a mask over the UV square (v down,
/// as the image's rows) of the texels each PART of the eyeball draws from — rasterized from the
/// UV triangles of the model's eye zones (Model::eyePartsOf; addEyePartTriangle below has the
/// rules). Empty where the model has one zone for the whole eyeball: the map is then read by its
/// picture alone.
struct ToonEyeParts {
    static constexpr uint8_t kUnknown = 0; ///< No part's texels (or a part the model does not name).
    static constexpr uint8_t kWhite = 1;   ///< The white of the eye (a sclera zone).
    static constexpr uint8_t kIris = 2;    ///< The iris (an iris zone).
    static constexpr uint8_t kPupil = 3;   ///< The pupil (a pupil zone).
    int                  size = 0;         ///< The mask is size x size cells.
    std::vector<uint8_t> cells;            ///< One of the constants above per cell, row by row.
    bool empty() const { return size <= 0 || cells.size() != static_cast<std::size_t>(size) * static_cast<std::size_t>(size); }
};

/// The size ToonEyeParts masks are made at: the grid an eye's map is reduced on (toonmapeye.cpp).
constexpr int kToonEyePartCells = 512;

/// One cartoon map WANTED, or MADE: the base color image it is of, whether it is the map of an
/// eye's surfaces (two kinds of surface may show one image — an atlas — and each has its own
/// map of it), and the map (null: wanted still, or none could be made).
struct ToonMapOf {
    std::shared_ptr<const DecodedImage> source;
    bool                                eye = false;
    std::shared_ptr<const DecodedImage> map;
    ToonEyeParts                        parts; ///< An eye's map: what the model says is where (may be empty).
};

/// The color distance, in display units (the map's own 0..1 values), within which colors are
/// one area at Color Merge @p colorMerge (0..1).
float toonMergeDistance(float colorMerge);

/// Everything that decides a cartoon map besides its source image (and, for an eye's map, the
/// model's parts, which are the model's own), as one number: two maps of one image made with the
/// same key are the same map. Never negative (-1 is "none" to the meshes). A map at the full
/// working size (the default maxSize) has the key it had before there were previews.
using ToonMapKey = std::int64_t;
ToonMapKey toonMapKey(const ToonMapOptions& options);

/// The cartoon map of @p source (RGBA8, display-referred — a base color map as it is uploaded):
/// RGBA8 again, at most kToonMapMaxSize a side (ToonMapOptions::maxSize, for a preview: less); opaque, but for an eye's map, whose alpha carries
/// its catchlights (0 = the dot). @p parts: for an eye's map, what the model says is where (null
/// or empty: read off the picture). Runs across the cores (parallelFor) and is safe to call off
/// the GUI thread; null for an empty image.
std::shared_ptr<DecodedImage> makeToonMap(const DecodedImage& source, const ToonMapOptions& options, const ToonEyeParts* parts = nullptr);

/// THE MASK'S RASTERIZER: marks, as @p part (ToonEyeParts::kWhite / kIris / kPupil), the cells of
/// @p parts that the UV triangle (a, b, c) draws from — (u, v) each, v down as the image's rows.
/// The mask is made (kToonEyePartCells a side, every cell kUnknown) at the first triangle. The
/// rules are the cartoon map's own, which is why they are here and not with the model:
///   - a triangle on a TILE of its own (an atlas numbered by tiles) is the image all the same: it
///     is taken back as a whole by the tile its least corner lies in;
///   - a cell is the triangle's if its middle lies in it OR WITHIN HALF A CELL of it (a
///     conservative edge), so a sliver thinner than a cell still marks the cells it runs through;
///   - a later call takes a cell from an earlier one: the caller adds the white's triangles
///     first, the iris's over them, the pupil's last (where two zones' triangles share a texel
///     the inner part has it).
/// A triangle with no area, or a corner that is not a number, marks nothing.
void addEyePartTriangle(ToonEyeParts& parts, uint8_t part, float au, float av, float bu, float bv, float cu, float cv);

} // namespace pose

#endif // TOONMAP_H
