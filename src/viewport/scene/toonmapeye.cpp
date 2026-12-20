// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonmapeye.cpp
 * @brief THE CARTOON MAP OF AN EYE (toonmap.h has what it is for): its paper made white, and the
 *        merged map reduced to the few flat colors a drawn eye has — a white, an iris with its
 *        rim, a black pupil — with a catchlight for each iris.
 *
 * makeToonMap (toonmap.cpp) reduces an eye's map to its CELLS first (eyeCells), calls whitenPaper
 * on them before the smoothing and flattenToFewColors after it — which paints the working image
 * from the cells — and the sharpening that follows turns the cells' borders into steps.
 * flattenToFewColors is an
 * ORCHESTRATOR over one EyeReduction — the map seen small, each cell's label, the palette — and
 * its steps are the functions of this file, in the order the long comment below tells them:
 * seedColors, labelByNearestSeed, mergeGroups, voteByNeighbourhood, absorbStrays, applyModelParts,
 * findIrises, drawIrises (per iris: its body and rim colors, what it encloses, its pupil, its
 * catchlight, its rim) and paintFromCells. Every reduction over the cells runs on ONE thread in a
 * fixed order: the same eye on every machine.
 *
 * Also here, at the end: addEyePartTriangle (toonmap.h), the rasterizer of the mask the reduction
 * reads the model's word from (ToonEyeParts) — its rules are this file's, whoever fills the mask.
 */

#include "toonmap_detail.h"

#include <array>
#include <utility>

namespace pose {

using namespace toonmapdetail;

namespace {

// AN EYE'S PAPER IS WHITE, in two steps. Its BRIGHTNESS: every texel divided by its local tone's
// — the white of the eye as it was photographed, grey toward the lids — and brought to this
// white. Its COLOR: the lightest of what that leaves IS the paper (the sclera: the pink toward
// the lids is darker), and the whole map is balanced so that it is neutral. What is drawn on the
// paper (the iris, the pupil, the dark ring between) keeps its darkness and its color RELATIVE
// to it. (Divided channel by channel by the local tone — the first cut — a grey sclera whose
// surroundings run pink came out cyan; by the brightness alone it stayed the cream it was.)
constexpr float kEyePaper = 0.94f;

// A DRAWN EYE IS A FEW FLAT COLORS: its white, its iris, its pupil (and the pink toward the lids,
// which the lids mostly hide). However hard an eye's map is merged, an iris keeps a lighter
// middle and a darker rim — soft now, but two tones and a gradient: detail a drawing does not
// have (the user, of the first cartoon eyes: "very little detail in the iris ... iris color
// should appear flat"). So the merged map is reduced to its few COLORS outright:
//   - seen small (a grid kEyeCells on the longer side), its colors are first gathered round
//     MANY seeds (kEyeSeeds: the paper, black — an atlas's unfilled background, or a pupil
//     painted black — and then, each in turn, the color furthest from every seed so far), each
//     cell taking its nearest;
//   - the seeds' groups are then MERGED, the two nearest in color first, for as long as two
//     stand within kEyeApart of each other: an iris's light middle, its body and its dark rim
//     are nearer each other than that and end up ONE color — their mean, by how much of each
//     there is — while a pupil is far from its iris, and the pink from both. (Group MEANS are
//     what is compared: single seeds are extremes, and by them a rim and a middle are as far
//     apart as an iris and its pupil. Centres refined round by round, as k-means refines them,
//     were tried before this: the pupil's wandered off to the rim and the eye had no pupil.)
//   - a cell then takes the color MOST of its neighbourhood has (twice): what a fibre or a vein
//     left of another color is a few cells, and goes;
//   - A STRAY TAKES THE COLOR ROUND IT: an iris's lightest fibres are nearer the white of the
//     eye than the iris's own color, its amber middle nearer the pink of the lids — a white ring
//     and a pink one inside the iris, by color alone. Of each color, a connected piece under
//     half the size of that color's largest piece is a stray (two eyes of one atlas are two
//     pieces of a size: neither is one), and takes the color most of what stands round it has —
//     counted over the pieces that are no strays themselves, round after round, so a stray
//     inside a stray waits for the one round it to be settled;
//   - WHAT IS AN IRIS. Where the MODEL says (ToonEyeParts: it has a zone for the iris), the
//     cells that zone draws from are the iris, each connected piece of them one iris; the white's
//     cells are paper and the pupil's black, whatever is painted there. That is the only
//     reliable word on a map that keeps the iris on an island of its own — a hazel iris on a
//     dark ground, nothing white in sight: read by its picture the iris is the lightest thing
//     there and comes out as PAPER, a white eye with a pupil in it (the user: "sometimes the iris
//     have no color"), and the white's own island, round and veined on a white ground, comes out
//     as an "iris" with a rim. Where the model has ONE zone for the whole eyeball the picture
//     is read: an iris is a piece of one color that is round, stands clear of the map's edges
//     and lies in the paper — or a BLACK piece that does (a brown so dark it merged with its
//     pupil: without this a dark-eyed character has a black disc for an eye, and no color to
//     set).
//   - AN IRIS'S COLOR is the merge's where the picture was read (the map made white first: the
//     iris's color relative to its white). An iris the model named, and a black one, take the
//     mean of the map AS IT WAS over their cells — the usual ones, not the darkest and lightest
//     — a little more vivid (kIrisVivid: a mean of fibres is duller than any of them). Or the
//     color SET for it (ToonMapOptions::irisCustom), whatever was painted.
//   - AN IRIS HAS A PUPIL AND A RIM. Its PUPIL is black and round: what the iris ENCLOSES (a
//     pupil of another color, or of another zone) is the pupil; where it encloses nothing (a
//     pupil painted as a dark shade of the iris — not far enough from it in color to be a color
//     of its own, and no nearer black than a dark brown iris is), it is looked for in the map as
//     it was — the dark cells about the iris's middle, darker than kPupilDark of what is usual
//     in it, connected, compact, centred — and drawn as a DISC of their area about their middle;
//     and where none is found either, one is drawn (kPupilFallback of the iris's radius): a
//     drawn eye has a pupil. Its RIM is the band along its outer edge, kIrisRim of the iris's
//     radius wide, in a darker shade of its color (kIrisRimShade): the outline a drawn eye's iris
//     has, which is in the map and so turns, scales and hides under a lid with the eye;
//     and its CATCHLIGHT is one round dot of white up and to the left of the pupil, across its
//     edge (kCatch*): handed back as a place and a size, and written into the map's ALPHA by
//     makeToonMap — a mask the cartoon shading lays white over by its Highlights setting, so the
//     dot is the eye's own (it turns with the eye and is there from every side, where a
//     highlight computed from the light falls under the upper lid in most views) and goes with
//     the highlights;
//   - the paper itself is WHITE (kEyePaper, neutral: what merged into it — a sclera's warmth,
//     the palest of the pink — is no color of a drawn eye's white);
//   - every texel is given its cells' colors, read between the cells — a border a cell wide,
//     which the sharpening that follows turns into a step along its middle.
constexpr int   kEyeCells = kToonEyePartCells; ///< The grid an eye's map is reduced on: the size the model's mask of its parts is made at (toonmap.h).
constexpr int   kEyeSeeds = 10;       ///< Black and the paper among them.
constexpr float kEyeSeedApart = 0.14f; ///< Display units: a seed is at least this far from every other.
constexpr float kEyeApart = 0.45f;    ///< Two groups nearer than this are one color.
constexpr float kEyePaperApart = 0.24f; ///< A group this near the paper IS paper.
constexpr float kEyeBlackApart = 0.20f; ///< ... and one this near black is black: a pupil's soft edge.
constexpr int   kEyeStrayRounds = 6;
constexpr int   kIrisLeastCells = 120;   ///< A smaller piece is no iris.
constexpr float kIrisRim = 0.10f;        ///< The rim's width, of the iris's radius.
constexpr float kIrisRimShade = 0.42f;   ///< ... and its color, of the iris's.
constexpr float kPupilDark = 0.62f;      ///< A pupil's cells: under this share of the iris's usual lightness.
constexpr float kPupilLeast = 0.015f;    ///< A pupil's area, of its iris's: no less,
constexpr float kPupilMost = 0.45f;      ///< ... and no more.
constexpr float kCatchOffset = 0.30f;    ///< The catchlight's middle: this far left of and above the pupil's, of the iris's radius.
constexpr float kCatchRadius = 0.17f;    ///< ... and its radius, of the iris's.
constexpr int   kIrisLeastNamed = 24;    ///< A piece of an iris ZONE's cells smaller than this is no iris.
constexpr float kIrisVivid = 1.3f;       ///< A measured iris color: this much of its own hue.
constexpr float kPupilFallback = 0.36f;  ///< The pupil drawn where none is found, of the iris's radius.

// The reduction's smaller numbers, each read where its step explains it:
constexpr float  kPaperSeedLuma = 0.8f;   ///< The paper's seed is the mean of the cells lighter than this.
constexpr float  kBlackSeedLuma = 0.04f;  ///< A cell darker than this is black's: it is no seed of a color.
constexpr int    kSeedStride = 6;         ///< The seeds are looked for among every sixth cell each way.
constexpr int    kVoteReach = 2;          ///< The neighbourhood a cell's color is voted over: this many cells each way (5 x 5).
constexpr float  kUsualFrom = 0.6f;       ///< A measured color is the mean of the cells from this share of the usual lightness ...
constexpr float  kUsualTo = 1.6f;         ///< ... to this: not the pupil's cells, not a highlight's.
constexpr int    kIrisBoxLong = 8;        ///< An iris read by its picture is ROUND: neither side of its box longer than kIrisBoxLong / kIrisBoxShort (1.6) of the other ...
constexpr int    kIrisBoxShort = 5;
constexpr double kIrisFill = 0.5;         ///< ... it fills this share of its box at least ...
constexpr double kIrisFillBlack = 0.65;   ///< ... a BLACK piece this much (a whole disc: the atlas's unfilled ground is black too) ...
constexpr int    kIrisInPaper = 7;        ///< ... and it lies IN THE PAPER: this many of every kIrisInPaperOf cells along its border are paper's.
constexpr int    kIrisInPaperOf = 10;
constexpr int    kIrisBoxMargin = 2;      ///< The box an iris is drawn in: its own, and this many cells more each way.
constexpr float  kHoleLeast = 0.01f;      ///< What an iris encloses is its pupil from this share of the iris's disc on.
constexpr int    kPupilUsualTenths = 6;   ///< "What is usual in the iris", for its pupil's search: the lightness this many tenths of its cells are under.
constexpr float  kPupilNearMiddle2 = 0.09f;  ///< A pupil is looked for (and its middle accepted) within 0.3 of the iris's radius of its middle: that share, squared ...
constexpr float  kPupilWithin2 = 0.5625f; ///< ... and its cells are gathered within 0.75 of the radius (squared).
constexpr float  kIrisRimLeast = 1.5f;    ///< The rim is this many cells wide at least.
constexpr float  kChamferDiagonal = 1.414f; ///< A cell across the grid's diagonal, for the rim's distance (1 along the grid).

constexpr float kPi = 3.14159265f;

constexpr uint8_t kBlack = 0; ///< The label of black: seed 0 ...
constexpr uint8_t kPaper = 1; ///< ... and of the paper: seed 1.

inline float distance2(const float* a, const float* b) {
    const float dr = a[0] - b[0];
    const float dg = a[1] - b[1];
    const float db = a[2] - b[2];
    return dr * dr + dg * dg + db * db;
}

/// THE STATE THE REDUCTION'S STEPS SHARE (flattenToFewColors runs them in order).
struct EyeReduction {
    ToneGrid    grid;      ///< The map seen small: each cell's color — and, at the very end, its palette color.
    std::size_t count = 0; ///< Its cells.
    float       centre[kEyeSeeds][3] = {}; ///< Each group's color: the seeds', then the groups' means, then the merged groups'.
    int         centres = 2;               ///< The seeds in use (black and the paper are the first two).
    double      members[kEyeSeeds] = {};   ///< Each group's cells, as the merge counts them.
    std::vector<uint8_t>              label;   ///< Per cell: its group; once the irises are drawn, its entry of the palette.
    std::vector<std::array<float, 3>> palette; ///< The colors the map is painted in: the groups', then each iris's body and rim.
    std::vector<uint8_t>              partOf;  ///< Per cell: what the model says it is (ToonEyeParts); empty where the model says nothing.
    bool                              named = false; ///< The model names its irises (it has a zone for them).

    const float* cellAt(std::size_t i) const { return grid.rgb.data() + i * 3; }
};

/// One iris found: its cells, their box in the grid, and its own color.
struct Iris {
    std::vector<int32_t> cells;
    int                  minX = 0;
    int                  maxX = -1;
    int                  minY = 0;
    int                  maxY = -1;
    float                color[3] = {0.0f, 0.0f, 0.0f};
};

/// The box an iris is drawn in — its own and kIrisBoxMargin cells more, within the grid — and
/// where a cell of the grid lies in the buffers laid over it.
struct IrisBox {
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
    int spanW = 0;
    int spanH = 0;

    std::size_t at(int x, int y) const { return static_cast<std::size_t>(y - y0) * static_cast<std::size_t>(spanW) + static_cast<std::size_t>(x - x0); }
    std::size_t size() const { return static_cast<std::size_t>(spanW) * static_cast<std::size_t>(spanH); }
};

/// The buffers the irises are found and drawn with, kept from one iris to the next.
struct IrisScratch {
    std::vector<int32_t> member;  ///< Per cell of the grid: which iris it is of (-1: none).
    std::vector<int32_t> stack;   ///< A flood fill's cells to visit (empty between fills).
    std::vector<int32_t> blob;    ///< The cells of a pupil being gathered.
    std::vector<float>   lumas;   ///< An iris's cells' lightness, for a median.
    std::vector<float>   reach;   ///< Per cell of an iris's box: its distance from what is outside the iris.
    std::vector<uint8_t> outside; ///< Per cell of an iris's box: it is outside the iris.
    std::vector<uint8_t> seen;    ///< Per cell of the grid: a pupil's fill has been here (cleared after each).
};

/// The squared distance, in cells, of grid cell @p i from (@p px, @p py).
inline float apart2(int32_t i, int gridW, float px, float py) {
    const float dx = static_cast<float>(i % gridW) - px;
    const float dy = static_cast<float>(i / gridW) - py;
    return dx * dx + dy * dy;
}

// THE SEEDS. [0] black; [1] the paper: the mean of the lightest cells; then the color
// furthest from all so far, among every sixth cell each way (one thread, a fixed order: the
// same seeds on every machine).
void seedColors(EyeReduction& r) {
    const ToneGrid& grid = r.grid;
    {
        double sum[3] = {0.0, 0.0, 0.0};
        double n = 0.0;
        for (std::size_t i = 0; i < r.count; ++i) {
            const float* c = r.cellAt(i);
            if (luma(c) > kPaperSeedLuma) {
                sum[0] += c[0];
                sum[1] += c[1];
                sum[2] += c[2];
                n += 1.0;
            }
        }
        for (int c = 0; c < 3; ++c) {
            r.centre[kPaper][c] = n > 0.0 ? static_cast<float>(sum[c] / n) : kEyePaper;
        }
    }
    int centres = 2;
    for (; centres < kEyeSeeds; ++centres) {
        float       furthest = -1.0f;
        std::size_t pick = 0;
        for (int gy = 0; gy < grid.h; gy += kSeedStride) {
            for (int gx = 0; gx < grid.w; gx += kSeedStride) {
                const std::size_t i = static_cast<std::size_t>(gy) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(gx);
                const float*      c = r.cellAt(i);
                if (luma(c) < kBlackSeedLuma) {
                    continue; // (black has its seed)
                }
                float nearest = 1.0e9f;
                for (int k = 0; k < centres; ++k) {
                    nearest = std::min(nearest, distance2(c, r.centre[k]));
                }
                if (nearest > furthest) {
                    furthest = nearest;
                    pick = i;
                }
            }
        }
        if (furthest < kEyeSeedApart * kEyeSeedApart) {
            break; // (nothing left that is a color of its own)
        }
        const float* c = r.cellAt(pick);
        r.centre[centres][0] = c[0];
        r.centre[centres][1] = c[1];
        r.centre[centres][2] = c[2];
    }
    r.centres = centres;
}

// Each cell takes its nearest seed.
void labelByNearestSeed(EyeReduction& r) {
    const ToneGrid& grid = r.grid;
    const int       centres = r.centres;
    r.label.assign(r.count, 0);
    parallelFor(grid.h, [&](int gy) {
        for (int gx = 0; gx < grid.w; ++gx) {
            const std::size_t i = static_cast<std::size_t>(gy) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(gx);
            const float*      c = r.cellAt(i);
            int               best = 0;
            float             least = 1.0e9f;
            for (int k = 0; k < centres; ++k) {
                const float d2 = distance2(c, r.centre[k]);
                if (d2 < least) {
                    least = d2;
                    best = k;
                }
            }
            r.label[i] = static_cast<uint8_t>(best);
        }
    });
}

// THE MERGE: each group's mean color and size as they stand (black stays black); then the paper
// takes every group near it, and black every group near it; then the two nearest groups become
// one, for as long as two stand within kEyeApart.
void mergeGroups(EyeReduction& r) {
    const int centres = r.centres;
    {
        double sum[kEyeSeeds][3] = {};
        for (int k = 0; k < kEyeSeeds; ++k) {
            r.members[k] = 0.0;
        }
        for (std::size_t i = 0; i < r.count; ++i) {
            const float* c = r.cellAt(i);
            const int    k = r.label[i];
            sum[k][0] += c[0];
            sum[k][1] += c[1];
            sum[k][2] += c[2];
            r.members[k] += 1.0;
        }
        for (int k = 1; k < centres; ++k) {
            if (r.members[k] > 0.0) {
                for (int c = 0; c < 3; ++c) {
                    r.centre[k][c] = static_cast<float>(sum[k][c] / r.members[k]);
                }
            }
        }
    }

    uint8_t into[kEyeSeeds];
    for (int k = 0; k < kEyeSeeds; ++k) {
        into[k] = static_cast<uint8_t>(k);
    }
    const auto alive = [&](int k) { return r.members[k] > 0.0 && into[k] == k; };
    const auto mergeInto = [&](int from, int to, bool keepColor) {
        if (!keepColor) {
            const double total = r.members[from] + r.members[to];
            for (int c = 0; c < 3; ++c) {
                r.centre[to][c] = static_cast<float>((r.centre[to][c] * r.members[to] + r.centre[from][c] * r.members[from]) / total);
            }
        }
        r.members[to] += r.members[from];
        r.members[from] = 0.0;
        for (int k = 0; k < kEyeSeeds; ++k) {
            if (into[k] == from) {
                into[k] = static_cast<uint8_t>(to);
            }
        }
    };
    for (int k = 2; k < centres; ++k) {
        if (alive(k) && distance2(r.centre[k], r.centre[kPaper]) < kEyePaperApart * kEyePaperApart) {
            mergeInto(k, kPaper, /*keepColor=*/true);
        }
    }
    for (int k = 2; k < centres; ++k) {
        if (alive(k) && distance2(r.centre[k], r.centre[kBlack]) < kEyeBlackApart * kEyeBlackApart) {
            mergeInto(k, kBlack, /*keepColor=*/true);
        }
    }
    for (;;) {
        float nearest = kEyeApart * kEyeApart;
        int   a = -1;
        int   b = -1;
        for (int i = 2; i < centres; ++i) {
            for (int j = i + 1; j < centres; ++j) {
                if (alive(i) && alive(j)) {
                    const float d2 = distance2(r.centre[i], r.centre[j]);
                    if (d2 < nearest) {
                        nearest = d2;
                        a = i;
                        b = j;
                    }
                }
            }
        }
        if (a < 0) {
            break;
        }
        mergeInto(b, a, /*keepColor=*/false);
    }
    for (std::size_t i = 0; i < r.count; ++i) {
        r.label[i] = into[r.label[i]];
    }
}

// What most of the neighbourhood has (5 x 5 cells), twice.
void voteByNeighbourhood(EyeReduction& r) {
    const ToneGrid&       grid = r.grid;
    std::vector<uint8_t>& label = r.label;
    for (int pass = 0; pass < 2; ++pass) {
        std::vector<uint8_t> voted(r.count);
        parallelFor(grid.h, [&](int gy) {
            for (int gx = 0; gx < grid.w; ++gx) {
                int votes[kEyeSeeds] = {};
                for (int dy = -kVoteReach; dy <= kVoteReach; ++dy) {
                    const int y = std::clamp(gy + dy, 0, grid.h - 1);
                    for (int dx = -kVoteReach; dx <= kVoteReach; ++dx) {
                        const int x = std::clamp(gx + dx, 0, grid.w - 1);
                        ++votes[label[static_cast<std::size_t>(y) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(x)]];
                    }
                }
                const std::size_t i = static_cast<std::size_t>(gy) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(gx);
                int               best = label[i];
                for (int k = 0; k < kEyeSeeds; ++k) {
                    if (votes[k] > votes[best]) {
                        best = k;
                    }
                }
                voted[i] = static_cast<uint8_t>(best);
            }
        });
        label.swap(voted);
    }
}

// The strays (a flood fill over the grid's cells, four neighbours each; black is no piece
// and has no say).
void absorbStrays(EyeReduction& r) {
    const ToneGrid&       grid = r.grid;
    const std::size_t     count = r.count;
    std::vector<uint8_t>& label = r.label;
    std::vector<int32_t>  patch(count);
    std::vector<int32_t>  stack;
    std::vector<int32_t>  sizes;
    std::vector<uint8_t>  colorOf;
    const auto            neighbours = [&](int32_t i, int32_t out[4]) {
        const int32_t x = i % grid.w;
        const int32_t y = i / grid.w;
        int           n = 0;
        if (x > 0) out[n++] = i - 1;
        if (x + 1 < grid.w) out[n++] = i + 1;
        if (y > 0) out[n++] = i - grid.w;
        if (y + 1 < grid.h) out[n++] = i + grid.w;
        return n;
    };
    for (int round = 0; round < kEyeStrayRounds; ++round) {
        std::fill(patch.begin(), patch.end(), -1);
        sizes.clear();
        colorOf.clear();
        for (int32_t first = 0; first < static_cast<int32_t>(count); ++first) {
            const uint8_t color = label[static_cast<std::size_t>(first)];
            if (color == kBlack || patch[static_cast<std::size_t>(first)] >= 0) {
                continue;
            }
            const int32_t id = static_cast<int32_t>(sizes.size());
            int32_t       size = 0;
            stack.push_back(first);
            patch[static_cast<std::size_t>(first)] = id;
            while (!stack.empty()) {
                const int32_t i = stack.back();
                stack.pop_back();
                ++size;
                int32_t   next[4];
                const int n = neighbours(i, next);
                for (int k = 0; k < n; ++k) {
                    const std::size_t j = static_cast<std::size_t>(next[k]);
                    if (label[j] == color && patch[j] < 0) {
                        patch[j] = id;
                        stack.push_back(next[k]);
                    }
                }
            }
            sizes.push_back(size);
            colorOf.push_back(color);
        }
        int32_t largest[kEyeSeeds] = {};
        for (std::size_t p = 0; p < sizes.size(); ++p) {
            largest[colorOf[p]] = std::max(largest[colorOf[p]], sizes[p]);
        }
        std::vector<uint8_t> stray(sizes.size(), 0);
        bool                 any = false;
        for (std::size_t p = 0; p < sizes.size(); ++p) {
            stray[p] = sizes[p] * 2 < largest[colorOf[p]] ? 1 : 0;
            any = any || stray[p] != 0;
        }
        if (!any) {
            break;
        }
        std::vector<std::array<int32_t, kEyeSeeds>> around(sizes.size());
        for (auto& votes : around) {
            votes.fill(0);
        }
        for (int32_t i = 0; i < static_cast<int32_t>(count); ++i) {
            const int32_t id = patch[static_cast<std::size_t>(i)];
            if (id < 0 || stray[static_cast<std::size_t>(id)] == 0) {
                continue;
            }
            int32_t   next[4];
            const int n = neighbours(i, next);
            for (int k = 0; k < n; ++k) {
                const int32_t other = patch[static_cast<std::size_t>(next[k])];
                if (other >= 0 && other != id && stray[static_cast<std::size_t>(other)] == 0) {
                    ++around[static_cast<std::size_t>(id)][colorOf[static_cast<std::size_t>(other)]];
                }
            }
        }
        bool changed = false;
        for (std::size_t i = 0; i < count; ++i) {
            const int32_t id = patch[i];
            if (id < 0 || stray[static_cast<std::size_t>(id)] == 0) {
                continue;
            }
            const auto& votes = around[static_cast<std::size_t>(id)];
            const int   best = static_cast<int>(std::max_element(votes.begin(), votes.end()) - votes.begin());
            if (votes[static_cast<std::size_t>(best)] > 0) {
                label[i] = static_cast<uint8_t>(best);
                changed = true;
            }
        }
        if (!changed) {
            break;
        }
    }
}

// THE PALETTE: the merged colors, the paper WHITE (neutral: what merged into it — a sclera's
// warmth, the palest of the pink — is no color of a drawn eye's white), and, added by drawIrises,
// each iris's own color and its rim's. (The merged colors are the merge's: a stray's cells
// TAKE a color and do not change it — counted in, an iris's amber middle paled its blue.)
void startPalette(EyeReduction& r) {
    r.palette.resize(static_cast<std::size_t>(kEyeSeeds));
    for (int k = 0; k < kEyeSeeds; ++k) {
        r.palette[static_cast<std::size_t>(k)] = {r.centre[k][0], r.centre[k][1], r.centre[k][2]};
    }
    r.palette[kPaper] = {kEyePaper, kEyePaper, kEyePaper};
}

// WHAT THE MODEL SAYS IS WHERE: each cell's part (the mask is over the UV square). The white's
// cells are paper and the pupil's black, whatever is painted there. @p planeW, @p planeH: the
// working image's size in texels.
void applyModelParts(EyeReduction& r, int planeW, int planeH, const ToonEyeParts* parts) {
    if (parts == nullptr || parts->empty()) {
        return;
    }
    const ToneGrid& grid = r.grid;
    r.partOf.assign(r.count, ToonEyeParts::kUnknown);
    for (int gy = 0; gy < grid.h; ++gy) {
        const float v = (static_cast<float>(gy) + 0.5f) * static_cast<float>(grid.block) / static_cast<float>(planeH);
        const int   py = std::clamp(static_cast<int>(v * static_cast<float>(parts->size)), 0, parts->size - 1);
        for (int gx = 0; gx < grid.w; ++gx) {
            const float u = (static_cast<float>(gx) + 0.5f) * static_cast<float>(grid.block) / static_cast<float>(planeW);
            const int   px = std::clamp(static_cast<int>(u * static_cast<float>(parts->size)), 0, parts->size - 1);
            const uint8_t     part = parts->cells[static_cast<std::size_t>(py) * static_cast<std::size_t>(parts->size) + static_cast<std::size_t>(px)];
            const std::size_t i = static_cast<std::size_t>(gy) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(gx);
            r.partOf[i] = part;
            r.named = r.named || part == ToonEyeParts::kIris;
            if (part == ToonEyeParts::kWhite) {
                r.label[i] = kPaper;
            } else if (part == ToonEyeParts::kPupil) {
                r.label[i] = kBlack;
            }
        }
    }
}

// The color of the map as it was (@p original) over @p cells: the mean of the usual ones, a
// little more vivid. @p lumas is scratch.
void measuredColor(const ToneGrid& original, const std::vector<int32_t>& cells, std::vector<float>& lumas, float out[3]) {
    const auto originalAt = [&](int32_t i) { return original.rgb.data() + static_cast<std::size_t>(i) * 3; };
    lumas.clear();
    for (const int32_t i : cells) {
        lumas.push_back(luma(originalAt(i)));
    }
    const auto middle = lumas.begin() + static_cast<std::ptrdiff_t>(lumas.size() / 2);
    std::nth_element(lumas.begin(), middle, lumas.end());
    const float usual = *middle;
    double      sum[3] = {0.0, 0.0, 0.0};
    double      n = 0.0;
    for (int pass = 0; pass < 2 && n == 0.0; ++pass) {
        for (const int32_t i : cells) {
            const float* c = originalAt(i);
            const float  l = luma(c);
            if (pass == 1 || (l >= kUsualFrom * usual && l <= kUsualTo * usual)) {
                sum[0] += c[0];
                sum[1] += c[1];
                sum[2] += c[2];
                n += 1.0;
            }
        }
    }
    const float mean[3] = {static_cast<float>(sum[0] / n), static_cast<float>(sum[1] / n), static_cast<float>(sum[2] / n)};
    const float grey = luma(mean);
    for (int c = 0; c < 3; ++c) {
        out[c] = std::clamp(grey + (mean[c] - grey) * kIrisVivid, 0.0f, 1.0f);
    }
}

// THE IRISES, FOUND: where the model names them, each connected piece of its iris zone's cells;
// else, read by the picture, each piece of one color that is round, clear of the map's edges and
// in the paper. Each with its own color (the merge's, or measured off the map as it was).
void findIrises(const EyeReduction& r, const ToneGrid& original, IrisScratch& scratch, std::vector<Iris>& irises) {
    const ToneGrid&             grid = r.grid;
    const std::vector<uint8_t>& label = r.label;
    const std::vector<uint8_t>& partOf = r.partOf;
    const bool                  named = r.named;
    std::vector<int32_t>&       stack = scratch.stack;
    std::vector<uint8_t>        taken(r.count, 0);
    for (int32_t first = 0; first < static_cast<int32_t>(r.count); ++first) {
        const std::size_t f = static_cast<std::size_t>(first);
        if (taken[f] != 0) {
            continue;
        }
        const uint8_t color = label[f];
        if (named ? partOf[f] != ToonEyeParts::kIris : (color == kPaper || (!partOf.empty() && partOf[f] != ToonEyeParts::kUnknown))) {
            continue;
        }
        // The piece: the iris zone's connected cells, or the connected cells of one color.
        Iris iris;
        iris.minX = grid.w;
        iris.minY = grid.h;
        int toPaper = 0;
        int toOther = 0;
        stack.push_back(first);
        taken[f] = 1;
        while (!stack.empty()) {
            const int32_t i = stack.back();
            stack.pop_back();
            iris.cells.push_back(i);
            const int x = i % grid.w;
            const int y = i / grid.w;
            iris.minX = std::min(iris.minX, x);
            iris.maxX = std::max(iris.maxX, x);
            iris.minY = std::min(iris.minY, y);
            iris.maxY = std::max(iris.maxY, y);
            const int32_t next[4] = {x > 0 ? i - 1 : -1, x + 1 < grid.w ? i + 1 : -1, y > 0 ? i - grid.w : -1,
                                     y + 1 < grid.h ? i + grid.w : -1};
            for (const int32_t j : next) {
                if (j < 0) {
                    continue;
                }
                const std::size_t js = static_cast<std::size_t>(j);
                const bool        same = named ? partOf[js] == ToonEyeParts::kIris : label[js] == color;
                if (same) {
                    if (taken[js] == 0) {
                        taken[js] = 1;
                        stack.push_back(j);
                    }
                } else if (label[js] == kPaper) {
                    ++toPaper;
                } else if (label[js] != kBlack) {
                    ++toOther;
                }
            }
        }
        const int    boxW = iris.maxX - iris.minX + 1;
        const int    boxH = iris.maxY - iris.minY + 1;
        const double area = static_cast<double>(iris.cells.size());
        if (named) {
            if (static_cast<int>(iris.cells.size()) < kIrisLeastNamed) {
                continue;
            }
            measuredColor(original, iris.cells, scratch.lumas, iris.color);
        } else {
            // Read by its picture: round, clear of the map's edges, in the paper — a black
            // piece a whole disc of it (the atlas's unfilled ground is black too).
            if (static_cast<int>(iris.cells.size()) < kIrisLeastCells || iris.minX == 0 || iris.minY == 0 || iris.maxX == grid.w - 1 ||
                iris.maxY == grid.h - 1 || boxW * kIrisBoxShort > boxH * kIrisBoxLong || boxH * kIrisBoxShort > boxW * kIrisBoxLong ||
                area < kIrisFill * boxW * boxH || toPaper * kIrisInPaperOf < (toPaper + toOther) * kIrisInPaper || toPaper == 0) {
                continue;
            }
            if (color == kBlack) {
                if (area < kIrisFillBlack * boxW * boxH) {
                    continue;
                }
                measuredColor(original, iris.cells, scratch.lumas, iris.color);
            } else {
                iris.color[0] = r.centre[color][0];
                iris.color[1] = r.centre[color][1];
                iris.color[2] = r.centre[color][2];
            }
        }
        irises.push_back(std::move(iris));
    }
}

// WHAT IS OUTSIDE AN IRIS, AND WHAT IT ENCLOSES: over its box, the cells that are not its own and
// can be reached from the box's border are outside (scratch.outside); those that cannot are its
// HOLE — the pupil — and are made black. Returns the hole's cells, and the sum of their places.
int blackenHole(EyeReduction& r, const IrisBox& box, int32_t id, IrisScratch& scratch, double& holeX, double& holeY) {
    const ToneGrid&             grid = r.grid;
    const std::vector<int32_t>& member = scratch.member;
    std::vector<int32_t>&       stack = scratch.stack;
    std::vector<uint8_t>&       outside = scratch.outside;
    const auto                  cellOf = [&](int x, int y) { return y * grid.w + x; };
    outside.assign(box.size(), 0);
    const auto reachOut = [&](int x, int y) {
        if (x < box.x0 || x > box.x1 || y < box.y0 || y > box.y1 || outside[box.at(x, y)] != 0 || member[static_cast<std::size_t>(cellOf(x, y))] == id) {
            return;
        }
        outside[box.at(x, y)] = 1;
        stack.push_back(cellOf(x, y));
    };
    for (int x = box.x0; x <= box.x1; ++x) {
        reachOut(x, box.y0);
        reachOut(x, box.y1);
    }
    for (int y = box.y0; y <= box.y1; ++y) {
        reachOut(box.x0, y);
        reachOut(box.x1, y);
    }
    while (!stack.empty()) {
        const int32_t i = stack.back();
        stack.pop_back();
        const int x = i % grid.w;
        const int y = i / grid.w;
        reachOut(x - 1, y);
        reachOut(x + 1, y);
        reachOut(x, y - 1);
        reachOut(x, y + 1);
    }
    int hole = 0;
    holeX = 0.0;
    holeY = 0.0;
    for (int y = box.y0; y <= box.y1; ++y) {
        for (int x = box.x0; x <= box.x1; ++x) {
            const int32_t i = cellOf(x, y);
            if (outside[box.at(x, y)] == 0 && member[static_cast<std::size_t>(i)] != id) {
                r.label[static_cast<std::size_t>(i)] = kBlack;
                ++hole;
                holeX += x;
                holeY += y;
            }
        }
    }
    return hole;
}

// THE PUPIL of an iris with no hole: looked for in the map as it was (@p original) — the dark
// cells about the iris's middle (@p cx, @p cy; @p radius in cells), connected, compact, centred —
// and drawn as a disc of their area about their middle; where none is found, one is drawn all
// the same (a drawn eye has a pupil). @p pupilX, @p pupilY: in, the iris's middle; out, the pupil's.
void drawPupil(EyeReduction& r, const ToneGrid& original, const Iris& iris, int32_t id, float cx, float cy, float radius, IrisScratch& scratch,
               float& pupilX, float& pupilY) {
    const ToneGrid&             grid = r.grid;
    const std::vector<int32_t>& member = scratch.member;
    std::vector<int32_t>&       stack = scratch.stack;
    std::vector<int32_t>&       blob = scratch.blob;
    std::vector<float>&         lumas = scratch.lumas;
    std::vector<uint8_t>&       seen = scratch.seen;
    const auto                  originalAt = [&](int32_t i) { return original.rgb.data() + static_cast<std::size_t>(i) * 3; };
    lumas.clear();
    for (const int32_t i : iris.cells) {
        lumas.push_back(luma(originalAt(i)));
    }
    const auto usual = lumas.begin() + static_cast<std::ptrdiff_t>(lumas.size() * kPupilUsualTenths / 10);
    std::nth_element(lumas.begin(), usual, lumas.end());
    const float darkBelow = kPupilDark * *usual;
    int32_t     seed = -1;
    float       least = darkBelow;
    for (const int32_t i : iris.cells) {
        if (apart2(i, grid.w, cx, cy) < kPupilNearMiddle2 * radius * radius) {
            const float l = luma(originalAt(i));
            if (l < least) {
                least = l;
                seed = i;
            }
        }
    }
    float pupil2 = 0.0f;
    if (seed >= 0) {
        blob.clear();
        stack.push_back(seed);
        seen[static_cast<std::size_t>(seed)] = 1;
        double blobX = 0.0;
        double blobY = 0.0;
        while (!stack.empty()) {
            const int32_t i = stack.back();
            stack.pop_back();
            blob.push_back(i);
            const int x = i % grid.w;
            const int y = i / grid.w;
            blobX += x;
            blobY += y;
            const int32_t next[4] = {x > 0 ? i - 1 : -1, x + 1 < grid.w ? i + 1 : -1, y > 0 ? i - grid.w : -1,
                                     y + 1 < grid.h ? i + grid.w : -1};
            for (const int32_t j : next) {
                if (j < 0 || seen[static_cast<std::size_t>(j)] != 0 || member[static_cast<std::size_t>(j)] != id) {
                    continue;
                }
                if (luma(originalAt(j)) < darkBelow && apart2(j, grid.w, cx, cy) < kPupilWithin2 * radius * radius) {
                    seen[static_cast<std::size_t>(j)] = 1;
                    stack.push_back(j);
                }
            }
        }
        for (const int32_t i : blob) {
            seen[static_cast<std::size_t>(i)] = 0;
        }
        const float share = static_cast<float>(blob.size()) / (kPi * radius * radius);
        const float px = static_cast<float>(blobX / static_cast<double>(blob.size()));
        const float py = static_cast<float>(blobY / static_cast<double>(blob.size()));
        const float offX = px - cx;
        const float offY = py - cy;
        if (share >= kPupilLeast && share <= kPupilMost && offX * offX + offY * offY < kPupilNearMiddle2 * radius * radius) {
            pupil2 = static_cast<float>(blob.size()) / kPi;
            pupilX = px;
            pupilY = py;
        }
    }
    if (pupil2 <= 0.0f) {
        pupil2 = kPupilFallback * kPupilFallback * radius * radius; // (a drawn eye has a pupil)
    }
    for (const int32_t i : iris.cells) {
        if (apart2(i, grid.w, pupilX, pupilY) <= pupil2) {
            r.label[static_cast<std::size_t>(i)] = kBlack;
        }
    }
}

// THE RIM: the iris's cells within its width of what is outside it (a chamfer distance over the
// box: 1 a cell along the grid, 1.414 across it) take the rim's color.
void drawRim(EyeReduction& r, const Iris& iris, const IrisBox& box, float radius, uint8_t bodyLabel, uint8_t rimLabel, IrisScratch& scratch) {
    const ToneGrid&             grid = r.grid;
    const std::vector<uint8_t>& outside = scratch.outside;
    std::vector<float>&         reach = scratch.reach;
    const int                   x0 = box.x0;
    const int                   y0 = box.y0;
    const int                   x1 = box.x1;
    const int                   y1 = box.y1;
    const auto                  at = [&](int x, int y) { return box.at(x, y); };
    const float                 rim = std::max(kIrisRimLeast, kIrisRim * radius);
    reach.assign(outside.size(), 1.0e9f);
    for (std::size_t k = 0; k < outside.size(); ++k) {
        if (outside[k] != 0) {
            reach[k] = 0.0f;
        }
    }
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            float d = reach[at(x, y)];
            if (x > x0) d = std::min(d, reach[at(x - 1, y)] + 1.0f);
            if (y > y0) {
                d = std::min(d, reach[at(x, y - 1)] + 1.0f);
                if (x > x0) d = std::min(d, reach[at(x - 1, y - 1)] + kChamferDiagonal);
                if (x < x1) d = std::min(d, reach[at(x + 1, y - 1)] + kChamferDiagonal);
            }
            reach[at(x, y)] = d;
        }
    }
    for (int y = y1; y >= y0; --y) {
        for (int x = x1; x >= x0; --x) {
            float d = reach[at(x, y)];
            if (x < x1) d = std::min(d, reach[at(x + 1, y)] + 1.0f);
            if (y < y1) {
                d = std::min(d, reach[at(x, y + 1)] + 1.0f);
                if (x < x1) d = std::min(d, reach[at(x + 1, y + 1)] + kChamferDiagonal);
                if (x > x0) d = std::min(d, reach[at(x - 1, y + 1)] + kChamferDiagonal);
            }
            reach[at(x, y)] = d;
        }
    }
    for (const int32_t i : iris.cells) {
        if (r.label[static_cast<std::size_t>(i)] == bodyLabel && reach[at(i % grid.w, i / grid.w)] <= rim) {
            r.label[static_cast<std::size_t>(i)] = rimLabel;
        }
    }
}

// THE IRISES, DRAWN, one after the other: its color — the one set for it, or its own — and its
// rim's join the palette; what it encloses is its pupil (blackenHole), else one is looked for or
// drawn (drawPupil); its catchlight is handed back; its rim is drawn (drawRim).
void drawIrises(EyeReduction& r, const ToneGrid& original, const ToonMapOptions& options, const std::vector<Iris>& irises, IrisScratch& scratch,
                std::vector<EyeDot>& catchlights) {
    const ToneGrid&                    grid = r.grid;
    std::vector<uint8_t>&              label = r.label;
    std::vector<std::array<float, 3>>& palette = r.palette;
    scratch.member.assign(r.count, -1);
    for (std::size_t n = 0; n < irises.size(); ++n) {
        for (const int32_t i : irises[n].cells) {
            scratch.member[static_cast<std::size_t>(i)] = static_cast<int32_t>(n);
        }
    }
    scratch.seen.assign(r.count, 0);
    for (std::size_t n = 0; n < irises.size() && palette.size() + 2 <= 255; ++n) {
        const Iris&   iris = irises[n];
        const int32_t id = static_cast<int32_t>(n);
        const float   cx = 0.5f * static_cast<float>(iris.minX + iris.maxX);
        const float   cy = 0.5f * static_cast<float>(iris.minY + iris.maxY);
        const float   radius = 0.25f * static_cast<float>(iris.maxX - iris.minX + 1 + iris.maxY - iris.minY + 1);

        // ITS COLOR — the one set for it, or its own — and its rim's.
        const float* own = options.irisCustom ? options.irisColor : iris.color;
        const std::array<float, 3> body = {std::clamp(own[0], 0.0f, 1.0f), std::clamp(own[1], 0.0f, 1.0f), std::clamp(own[2], 0.0f, 1.0f)};
        const uint8_t bodyLabel = static_cast<uint8_t>(palette.size());
        palette.push_back(body);
        const uint8_t rimLabel = static_cast<uint8_t>(palette.size());
        palette.push_back({body[0] * kIrisRimShade, body[1] * kIrisRimShade, body[2] * kIrisRimShade});
        for (const int32_t i : iris.cells) {
            label[static_cast<std::size_t>(i)] = bodyLabel;
        }

        // WHAT IS OUTSIDE IT, AND WHAT IT ENCLOSES: over its box and a little more.
        IrisBox box;
        box.x0 = std::max(iris.minX - kIrisBoxMargin, 0);
        box.y0 = std::max(iris.minY - kIrisBoxMargin, 0);
        box.x1 = std::min(iris.maxX + kIrisBoxMargin, grid.w - 1);
        box.y1 = std::min(iris.maxY + kIrisBoxMargin, grid.h - 1);
        box.spanW = box.x1 - box.x0 + 1;
        box.spanH = box.y1 - box.y0 + 1;
        double    holeX = 0.0;
        double    holeY = 0.0;
        const int hole = blackenHole(r, box, id, scratch, holeX, holeY);

        // THE PUPIL: the hole; else looked for in the map as it was; else drawn.
        float pupilX = cx;
        float pupilY = cy;
        if (static_cast<float>(hole) >= kHoleLeast * kPi * radius * radius) {
            pupilX = static_cast<float>(holeX / hole);
            pupilY = static_cast<float>(holeY / hole);
        } else {
            drawPupil(r, original, iris, id, cx, cy, radius, scratch, pupilX, pupilY);
        }

        // THE CATCHLIGHT (the cells' middles, in texels).
        EyeDot dot;
        dot.x = (pupilX - kCatchOffset * radius + 0.5f) * static_cast<float>(grid.block);
        dot.y = (pupilY - kCatchOffset * radius + 0.5f) * static_cast<float>(grid.block);
        dot.radius = kCatchRadius * radius * static_cast<float>(grid.block);
        catchlights.push_back(dot);

        drawRim(r, iris, box, radius, bodyLabel, rimLabel, scratch);
    }
}

// Every texel its cells' colors, read between the cells.
void paintFromCells(EyeReduction& r, Plane& plane) {
    ToneGrid& grid = r.grid;
    for (std::size_t i = 0; i < r.count; ++i) {
        const std::array<float, 3>& c = r.palette[r.label[i]];
        grid.rgb[i * 3 + 0] = c[0];
        grid.rgb[i * 3 + 1] = c[1];
        grid.rgb[i * 3 + 2] = c[2];
    }
    const std::size_t stride = static_cast<std::size_t>(plane.w) * 3;
    forEachRow(plane.h, [&](int y) {
        float* row = plane.rgb.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < plane.w; ++x) {
            grid.at(x, y, row + static_cast<std::size_t>(x) * 3);
        }
    });
}

} // namespace

namespace toonmapdetail {

ToneGrid eyeCells(const Plane& plane) {
    return blockMeans(plane, (std::max(plane.w, plane.h) + kEyeCells - 1) / kEyeCells);
}

void whitenPaper(Plane& plane, const ToneGrid& tone) {
    const std::size_t stride = static_cast<std::size_t>(plane.w) * 3;
    forEachRow(plane.h, [&](int y) {
        float* row = plane.rgb.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < plane.w; ++x) {
            float around[3];
            tone.at(x, y, around);
            const float scale = kEyePaper / std::max(luma(around), 0.02f);
            for (int c = 0; c < 3; ++c) {
                row[x * 3 + c] = row[x * 3 + c] * scale; // (clamped after the balance)
            }
        }
    });
    // The paper's own color: the mean of the lightest sixth of the texels (every third each way
    // is plenty, and one thread keeps the sum the same on every machine).
    static constexpr int        kBins = 256;
    std::array<uint32_t, kBins> histogram{};
    uint32_t                    counted = 0;
    const auto                  binOf = [](float l) { return std::clamp(static_cast<int>(l * 200.0f), 0, kBins - 1); };
    for (int y = 0; y < plane.h; y += 3) {
        const float* row = plane.rgb.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < plane.w; x += 3) {
            const float l = luma(row + static_cast<std::size_t>(x) * 3);
            if (l > 0.05f) { // (an atlas's unfilled background is no paper)
                ++histogram[static_cast<std::size_t>(binOf(l))];
                ++counted;
            }
        }
    }
    float balance[3] = {1.0f, 1.0f, 1.0f};
    if (counted > 0) {
        int      lightest = kBins - 1;
        uint32_t above = 0;
        while (lightest > 0 && above + histogram[static_cast<std::size_t>(lightest)] < counted / 6) {
            above += histogram[static_cast<std::size_t>(lightest)];
            --lightest;
        }
        double sum[3] = {0.0, 0.0, 0.0};
        for (int y = 0; y < plane.h; y += 3) {
            const float* row = plane.rgb.data() + static_cast<std::size_t>(y) * stride;
            for (int x = 0; x < plane.w; x += 3) {
                const float* p = row + static_cast<std::size_t>(x) * 3;
                if (binOf(luma(p)) >= lightest) {
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                }
            }
        }
        const double grey = 0.299 * sum[0] + 0.587 * sum[1] + 0.114 * sum[2];
        for (int c = 0; c < 3; ++c) {
            // (Within reason: a map that is one color all over has no paper to balance on.)
            balance[c] = sum[c] > 1.0e-6 ? std::clamp(static_cast<float>(grey / sum[c]), 0.7f, 1.4f) : 1.0f;
        }
    }
    forEachRow(plane.h, [&](int y) {
        float* row = plane.rgb.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < plane.w; ++x) {
            for (int c = 0; c < 3; ++c) {
                row[x * 3 + c] = std::clamp(row[x * 3 + c] * balance[c], 0.0f, 1.0f);
            }
        }
    });
}

void flattenToFewColors(Plane& plane, ToneGrid cells, const ToneGrid& original, const ToonEyeParts* parts, const ToonMapOptions& options,
                        std::vector<EyeDot>& catchlights) {
    EyeReduction r;
    r.grid = std::move(cells);
    r.count = static_cast<std::size_t>(r.grid.w) * static_cast<std::size_t>(r.grid.h);
    seedColors(r);
    labelByNearestSeed(r);
    mergeGroups(r);
    voteByNeighbourhood(r);
    absorbStrays(r);
    startPalette(r);
    applyModelParts(r, plane.w, plane.h, parts);
    IrisScratch       scratch;
    std::vector<Iris> irises;
    findIrises(r, original, scratch, irises);
    drawIrises(r, original, options, irises, scratch, catchlights);
    paintFromCells(r, plane);
}

} // namespace toonmapdetail

void addEyePartTriangle(ToonEyeParts& parts, uint8_t part, float au, float av, float bu, float bv, float cu, float cv) {
    const int   size = kToonEyePartCells;
    const float scale = static_cast<float>(size);
    if (parts.empty()) {
        parts.size = size;
        parts.cells.assign(static_cast<std::size_t>(size) * static_cast<std::size_t>(size), ToonEyeParts::kUnknown);
    }
    // (A tile of its own — an atlas numbered by tiles — is the image all the same: the triangle
    // is taken back as a whole by the tile its least corner lies in.)
    const float tileU = std::floor(std::min(au, std::min(bu, cu)));
    const float tileV = std::floor(std::min(av, std::min(bv, cv)));
    const float ax = (au - tileU) * scale;
    const float ay = (av - tileV) * scale;
    const float bx = (bu - tileU) * scale;
    const float by = (bv - tileV) * scale;
    const float cx = (cu - tileU) * scale;
    const float cy = (cv - tileV) * scale;
    const float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    if (!std::isfinite(area) || std::abs(area) < 1.0e-9f) {
        return;
    }
    // (Clamped as a float first: a triangle that runs on over many tiles must not overflow the cast.)
    const float last = static_cast<float>(size - 1);
    const int   x0 = static_cast<int>(std::clamp(std::floor(std::min(ax, std::min(bx, cx))), 0.0f, last));
    const int   x1 = static_cast<int>(std::clamp(std::ceil(std::max(ax, std::max(bx, cx))), 0.0f, last));
    const int   y0 = static_cast<int>(std::clamp(std::floor(std::min(ay, std::min(by, cy))), 0.0f, last));
    const int   y1 = static_cast<int>(std::clamp(std::ceil(std::max(ay, std::max(by, cy))), 0.0f, last));
    // A cell is the triangle's if its middle lies in it, or within half a cell of it (the edge
    // functions over the edge's length: a distance in cells).
    const float sign = area > 0.0f ? 1.0f : -1.0f;
    const auto  edge = [sign](float px, float py, float qx, float qy, float x, float y) {
        const float dx = qx - px;
        const float dy = qy - py;
        const float length = std::max(std::sqrt(dx * dx + dy * dy), 1.0e-6f);
        return sign * (dx * (y - py) - dy * (x - px)) / length;
    };
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const float px = static_cast<float>(x) + 0.5f;
            const float py = static_cast<float>(y) + 0.5f;
            if (edge(ax, ay, bx, by, px, py) >= -0.5f && edge(bx, by, cx, cy, px, py) >= -0.5f && edge(cx, cy, ax, ay, px, py) >= -0.5f) {
                parts.cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x)] = part;
            }
        }
    }
}

} // namespace pose
