// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_grade.cpp
 * @brief The second half of PoseStudioCameraLookCheck: what the Post Processing tab's Color
 *        Adjustments, Color Grading, Bloom & Glare, Image Enhancement and Film Grain groups
 *        promise (scene/cameralook.h steps 6 to 9, scene/colorlut.h), on pictures and files the
 *        tool makes — no Qt, no device.
 *
 * EXPOSURE is a gain in stops that keeps light brighter than white. THE GRADE changes nothing as
 * made (to the bit); Brightness and Contrast keep black and white where they are and never turn
 * a tone curve back on itself; Shadows, Highlights, Whites and Blacks each move their own end of
 * the range; Saturation at nothing is a grey picture, Vibrance spares what is vivid already, Hue
 * turns colors and leaves greys; a white tint is no tint, and each tint colors its own range. A
 * COLOR LUT (.cube) is read as the format says — red fastest, a 1D table as three curves, another
 * input range resampled — refused with its line where it is damaged, kept per file until the
 * file changes, and mixed in by its strength. The grade is applied to what is THERE in a
 * transparent picture. IMAGE ENHANCEMENT: sharpening overshoots an edge and leaves a flat
 * picture alone; Texture raises or lowers fine contrast, Clarity the contrast across a broad
 * edge; Dehaze takes a veil off and adds one. THE BLOOM'S softness widens its knee, its tint
 * colors it; HALATION is a second glow of its own radius and color, and the two add up. THE
 * GRAIN's roughness and color; and the halves a Cartoon render applies a look in still make the
 * whole.
 *
 * The viewport applies the same look in a shader (shaders/composite.frag), which this tool cannot
 * run: tools/ikscripts/check_post.txt and render/post.txt compare the two in the application.
 */

#include "check_grade.h"

#include "cameralook.h"
#include "colorcurves.h"
#include "colorlut.h"

#include "checktool.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using pose::CameraLook;
using pose::ColorLut;
using pose::GradeTerms;
using pose::PostSettings;

namespace {

using checktool::check;
using checktool::nearly;

std::string numbers(float a, float b, float c = 0.0f) {
    char text[96];
    std::snprintf(text, sizeof(text), "%.4f / %.4f / %.4f", static_cast<double>(a), static_cast<double>(b), static_cast<double>(c));
    return text;
}

std::string numbers(const glm::vec3& v) {
    return numbers(v.r, v.g, v.b);
}

std::vector<float> flat(int w, int h, float r, float g, float b, float a = 1.0f) {
    std::vector<float> picture(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    for (std::size_t i = 0; i < picture.size(); i += 4) {
        picture[i] = r;
        picture[i + 1] = g;
        picture[i + 2] = b;
        picture[i + 3] = a;
    }
    return picture;
}

const float* at(const std::vector<float>& picture, int w, int x, int y) {
    return picture.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u;
}

float* at(std::vector<float>& picture, int w, int x, int y) {
    return picture.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u;
}

bool near3(const glm::vec3& a, const glm::vec3& b, float within) {
    return nearly(a.r, b.r, within) && nearly(a.g, b.g, within) && nearly(a.b, b.b, within);
}

/// The grade of a look made by @p set, on the display color @p e.
template <typename Set>
glm::vec3 graded(Set set, const glm::vec3& e) {
    CameraLook look;
    set(look);
    return pose::gradeDisplay(pose::gradeTermsOf(look), e);
}

/// Whether a look's tone curve never turns back on itself (greys in, greys out, none darker than
/// the one before it).
template <typename Set>
bool monotone(Set set) {
    float last = -1.0f;
    for (int i = 0; i <= 256; ++i) {
        const float in = static_cast<float>(i) / 256.0f;
        const float out = graded(set, glm::vec3(in)).g;
        if (out < last - 1.0e-6f) {
            return false;
        }
        last = out;
    }
    return true;
}

/// The worst difference between two pictures' numbers.
float worstDifference(const std::vector<float>& a, const std::vector<float>& b) {
    float worst = 0.0f;
    for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
        worst = std::max(worst, std::abs(a[i] - b[i]));
    }
    return worst;
}

void checkExposure() {
    checktool::section("exposure");
    PostSettings post;
    post.exposure = 1.0f;
    const CameraLook up = pose::cameraLookOf(nullptr, post);
    post.exposure = -2.0f;
    const CameraLook down = pose::cameraLookOf(nullptr, post);
    check(up.exposed() && up.any() && !up.grades() && up.exposure == 2.0f && down.exposure == 0.25f,
          "the exposure is a gain in stops: one stop up is twice the light, two down a quarter", numbers(up.exposure, down.exposure));
    std::vector<float> picture = flat(32, 24, 0.2f, 0.1f, 0.05f, 0.5f);
    pose::applyCameraLook(picture.data(), 32, 24, up);
    const float* p = at(picture, 32, 7, 5);
    check(nearly(p[0], 0.4f, 1.0e-6f) && nearly(p[1], 0.2f, 1.0e-6f) && nearly(p[2], 0.1f, 1.0e-6f) && p[3] == 0.5f,
          "… on every channel alike, the coverage left alone", numbers(p[0], p[1], p[2]));
    std::vector<float> bright = flat(16, 16, 3.0f, 3.0f, 3.0f);
    pose::applyCameraLook(bright.data(), 16, 16, up, true, nullptr, true);
    check(nearly(at(bright, 16, 3, 3)[0], 6.0f, 1.0e-5f), "light brighter than white stays brighter than white (nothing is clipped)",
          numbers(at(bright, 16, 3, 3)[0], 6.0f));
}

void checkAdjustments() {
    checktool::section("the color adjustments");
    const glm::vec3 samples[] = {glm::vec3(0.0f),           glm::vec3(1.0f),          glm::vec3(0.5f),
                                 glm::vec3(0.8f, 0.4f, 0.2f), glm::vec3(0.03f, 0.9f, 0.31f), glm::vec3(0.123f, 0.456f, 0.789f)};
    bool same = true;
    for (const glm::vec3& c : samples) {
        same = same && pose::gradeDisplay(pose::gradeTermsOf(CameraLook()), c) == c;
    }
    check(same, "as made the grade changes no color, to the bit");

    // Brightness.
    const auto brighter = [](CameraLook& l) { l.brightness = 0.5f; };
    const auto darker = [](CameraLook& l) { l.brightness = -0.5f; };
    const float up = graded(brighter, glm::vec3(0.5f)).g;
    const float down = graded(darker, glm::vec3(0.5f)).g;
    check(up > 0.58f && up < 0.66f && down < 0.42f && down > 0.34f && graded(brighter, glm::vec3(0.0f)) == glm::vec3(0.0f) &&
              graded(brighter, glm::vec3(1.0f)) == glm::vec3(1.0f) && graded(darker, glm::vec3(1.0f)) == glm::vec3(1.0f),
          "Brightness lifts or lowers the middle tones and keeps black black and white white", numbers(down, up));
    // Contrast.
    const auto more = [](CameraLook& l) { l.contrast = 0.5f; };
    const auto less = [](CameraLook& l) { l.contrast = -0.5f; };
    const float moreLow = graded(more, glm::vec3(0.25f)).g;
    const float moreHigh = graded(more, glm::vec3(0.75f)).g;
    const float lessLow = graded(less, glm::vec3(0.25f)).g;
    check(moreLow < 0.21f && moreHigh > 0.79f && nearly(moreLow + moreHigh, 1.0f, 1.0e-5f) && lessLow > 0.28f &&
              nearly(graded(more, glm::vec3(0.5f)).g, 0.5f, 1.0e-6f) && graded(more, glm::vec3(1.0f)) == glm::vec3(1.0f) &&
              graded(more, glm::vec3(0.0f)) == glm::vec3(0.0f),
          "Contrast parts the tones about middle grey (and brings them together), keeping the ends", numbers(moreLow, moreHigh, lessLow));
    // The four tonal ranges.
    const auto shadowsUp = [](CameraLook& l) { l.shadows = 1.0f; };
    const auto highlightsUp = [](CameraLook& l) { l.highlights = 1.0f; };
    const float shadowAtDark = graded(shadowsUp, glm::vec3(0.25f)).g - 0.25f;
    const float shadowAtLight = graded(shadowsUp, glm::vec3(0.75f)).g - 0.75f;
    const float highAtDark = graded(highlightsUp, glm::vec3(0.25f)).g - 0.25f;
    const float highAtLight = graded(highlightsUp, glm::vec3(0.75f)).g - 0.75f;
    check(nearly(shadowAtDark, pose::kGradeToneShift, 1.0e-4f) && shadowAtLight > 0.0f && shadowAtLight < shadowAtDark * 0.2f &&
              graded(shadowsUp, glm::vec3(0.0f)) == glm::vec3(0.0f) && graded(shadowsUp, glm::vec3(1.0f)) == glm::vec3(1.0f),
          "Shadows moves the dark tones, hardly the light ones, and neither black nor white", numbers(shadowAtDark, shadowAtLight));
    check(nearly(highAtLight, pose::kGradeToneShift, 1.0e-4f) && highAtDark > 0.0f && highAtDark < highAtLight * 0.2f &&
              nearly(shadowAtLight, highAtDark, 1.0e-5f),
          "Highlights moves the light tones, hardly the dark ones: the shadows' mirror image", numbers(highAtLight, highAtDark));
    const auto whitesDown = [](CameraLook& l) { l.whites = -1.0f; };
    const auto whitesUp = [](CameraLook& l) { l.whites = 1.0f; };
    const auto blacksUp = [](CameraLook& l) { l.blacks = 1.0f; };
    const auto blacksDown = [](CameraLook& l) { l.blacks = -1.0f; };
    check(nearly(graded(whitesDown, glm::vec3(1.0f)).g, 1.0f - pose::kGradeRangeShift, 1.0e-5f) &&
              graded(whitesDown, glm::vec3(0.0f)) == glm::vec3(0.0f) && graded(whitesUp, glm::vec3(0.9f)) == glm::vec3(1.0f) &&
              std::abs(graded(whitesUp, glm::vec3(0.2f)).g - 0.2f) < 0.005f,
          "Whites moves the brightest tones (up, they clip to white) and leaves the dark ones", numbers(graded(whitesDown, glm::vec3(1.0f)).g, 0.0f));
    check(nearly(graded(blacksUp, glm::vec3(0.0f)).g, pose::kGradeRangeShift, 1.0e-5f) &&
              graded(blacksUp, glm::vec3(1.0f)) == glm::vec3(1.0f) && graded(blacksDown, glm::vec3(0.1f)) == glm::vec3(0.0f) &&
              std::abs(graded(blacksDown, glm::vec3(0.8f)).g - 0.8f) < 0.005f,
          "Blacks moves the darkest tones (down, they clip to black) and leaves the light ones", numbers(graded(blacksUp, glm::vec3(0.0f)).g, 0.0f));
    const auto shadowsDown = [](CameraLook& l) { l.shadows = -1.0f; };
    const auto highlightsDown = [](CameraLook& l) { l.highlights = -1.0f; };
    const auto everything = [](CameraLook& l) {
        l.brightness = -1.0f;
        l.contrast = 1.0f;
        l.shadows = -1.0f;
        l.highlights = 1.0f;
    };
    check(monotone(brighter) && monotone(darker) && monotone(more) && monotone(less) && monotone(shadowsUp) && monotone(shadowsDown) &&
              monotone(highlightsUp) && monotone(highlightsDown) && monotone(whitesUp) && monotone(whitesDown) && monotone(blacksUp) &&
              monotone(blacksDown) && monotone(everything),
          "no slider turns the tone curve back on itself: a lighter grey never comes out darker than a darker one");
    check(graded(shadowsDown, glm::vec3(0.02f)).g > 0.0f && graded(shadowsDown, glm::vec3(0.1f)).g > 0.0f,
          "… and Shadows all the way down crushes no dark tone to black", numbers(graded(shadowsDown, glm::vec3(0.02f)).g, graded(shadowsDown, glm::vec3(0.1f)).g));

    // Saturation, vibrance, hue.
    const glm::vec3 orange(0.8f, 0.4f, 0.2f);
    const float     luma = pose::colorcurves::luminance709(orange.r, orange.g, orange.b);
    const glm::vec3 grey = graded([](CameraLook& l) { l.saturation = 0.0f; }, orange);
    const glm::vec3 vivid = graded([](CameraLook& l) { l.saturation = 1.5f; }, orange);
    check(near3(grey, glm::vec3(luma), 1.0e-6f) && vivid.r > orange.r && vivid.b < orange.b &&
              nearly(pose::colorcurves::luminance709(vivid.r, vivid.g, vivid.b), luma, 1.0e-5f) &&
              graded([](CameraLook& l) { l.saturation = 2.0f; }, glm::vec3(0.37f)) == glm::vec3(0.37f),
          "Saturation at nothing is the grey of the color's own brightness; more parts it from that grey, and a grey stays grey",
          numbers(grey));
    const glm::vec3 muted(0.5f, 0.45f, 0.4f);
    const glm::vec3 red(1.0f, 0.0f, 0.0f);
    const auto      vibrant = [](CameraLook& l) { l.vibrance = 0.5f; };
    const glm::vec3 mutedUp = graded(vibrant, muted);
    const float     gained = (mutedUp.r - mutedUp.b) / (muted.r - muted.b);
    check(nearly(gained, 1.45f, 1.0e-3f) && graded(vibrant, red) == red &&
              (graded([](CameraLook& l) { l.vibrance = -1.0f; }, muted).r - graded([](CameraLook& l) { l.vibrance = -1.0f; }, muted).b) <
                  (muted.r - muted.b) * 0.2f,
          "Vibrance strengthens the muted colors and spares the ones that are vivid already", numbers(gained, 1.45f));
    const glm::vec3 turned = graded([](CameraLook& l) { l.hue = 120.0f; }, red);
    const glm::vec3 turnedBack = graded([](CameraLook& l) { l.hue = -120.0f; }, red);
    check(turned.g > turned.r + 0.2f && turned.g > turned.b + 0.2f && turnedBack.b > turnedBack.r + 0.2f &&
              near3(graded([](CameraLook& l) { l.hue = 77.0f; }, glm::vec3(0.4f)), glm::vec3(0.4f), 1.0e-5f) &&
              near3(graded([](CameraLook& l) { l.hue = 180.0f; }, orange), graded([](CameraLook& l) { l.hue = -180.0f; }, orange), 1.0e-5f),
          "Hue turns the colors round the wheel (red a third of the way is green, the other way blue) and leaves a grey alone",
          numbers(turned));
}

void checkTints() {
    checktool::section("color grading: the tints");
    check(pose::tintOffset(glm::vec3(1.0f)) == glm::vec3(0.0f) && pose::tintOffset(glm::vec3(0.3f)) == glm::vec3(0.0f),
          "a white tint — or any grey — is no tint, exactly");
    const glm::vec3 blue = pose::tintOffset(glm::vec3(0.0f, 0.0f, 1.0f));
    check(blue.b > 0.4f && blue.r < 0.0f && nearly(blue.r, blue.g, 1.0e-6f) &&
              std::abs(pose::colorcurves::luminance709(blue.r, blue.g, blue.b)) < 1.0e-5f,
          "a tint pushes toward its color and away from the others, brightness for brightness", numbers(blue));
    const auto shadowBlue = [&](CameraLook& l) { l.shadowTint = blue; };
    const auto midBlue = [&](CameraLook& l) { l.midtoneTint = blue; };
    const auto highBlue = [&](CameraLook& l) { l.highlightTint = blue; };
    const glm::vec3 dark = graded(shadowBlue, glm::vec3(0.1f));
    check(dark.b > 0.4f && dark.r < 0.1f && graded(shadowBlue, glm::vec3(1.0f)) == glm::vec3(1.0f) &&
              graded(shadowBlue, glm::vec3(0.9f)).b - 0.9f < 0.01f,
          "the Shadow Tint colors the dark tones and not the light ones", numbers(dark));
    const glm::vec3 light = graded(highBlue, glm::vec3(0.9f));
    check(light.r < 0.9f - 0.02f && light.b > 0.9f && graded(highBlue, glm::vec3(0.0f)) == glm::vec3(0.0f) &&
              std::abs(graded(highBlue, glm::vec3(0.1f)).r - 0.1f) < 0.001f,
          "the Highlight Tint colors the light tones and not the dark ones", numbers(light));
    const glm::vec3 middle = graded(midBlue, glm::vec3(0.5f));
    check(near3(middle, glm::vec3(0.5f) + blue, 1.0e-5f) && graded(midBlue, glm::vec3(0.0f)) == glm::vec3(0.0f) &&
              graded(midBlue, glm::vec3(1.0f)) == glm::vec3(1.0f),
          "the Midtone Tint is strongest at middle grey and gone at black and white", numbers(middle));
    PostSettings post;
    post.midtoneTint = glm::vec3(1.0f, 0.5f, 0.2f);
    const CameraLook look = pose::cameraLookOf(nullptr, post);
    check(look.grades() && look.midtoneTint.r > 0.0f && look.midtoneTint.b < 0.0f && look.shadowTint == glm::vec3(0.0f),
          "a tint chosen in the tab is a grade; the ones left white are none");
}

/// The text of a .cube table of @p size points a side whose output for the input (r, g, b) is
/// @p of(r, g, b).
template <typename Of>
std::string cubeText(int size, Of of) {
    ColorLut lut = pose::identityColorLut(size);
    for (std::size_t i = 0; i + 2 < lut.rgb.size(); i += 3) {
        const glm::vec3 out = of(glm::vec3(lut.rgb[i], lut.rgb[i + 1], lut.rgb[i + 2]));
        lut.rgb[i] = out.r;
        lut.rgb[i + 1] = out.g;
        lut.rgb[i + 2] = out.b;
    }
    return pose::colorLutText(lut);
}

void checkLutReader() {
    checktool::section("color grading: the .cube reader");
    const ColorLut  identity = pose::identityColorLut(17);
    const glm::vec3 probe(0.123f, 0.456f, 0.789f);
    check(identity.size == 17 && !identity.empty() && near3(identity.at(probe), probe, 1.0e-6f) &&
              near3(identity.at(glm::vec3(2.0f, -1.0f, 0.5f)), glm::vec3(1.0f, 0.0f, 0.5f), 1.0e-6f) && ColorLut().at(probe) == probe,
          "a table that changes nothing gives every color back (one outside it reads its edge; no table at all is no change)");
    ColorLut    read;
    std::string error;
    const bool  roundTrip = pose::readColorLut(pose::colorLutText(identity), read, error);
    check(roundTrip && read.size == 17 && read.rgb.size() == identity.rgb.size() && worstDifference(read.rgb, identity.rgb) < 1.0e-6f,
          "a table written out is read back as it was", error);
    // Red fastest: a table whose output is its input's red alone.
    const std::string redOnly = "TITLE \"red only\"\r\n# a comment\r\n\r\nLUT_3D_SIZE 2\r\n"
                                "0 0 0\r\n1 0 0\r\n0 0 0\r\n1 0 0\r\n0 0 0\r\n1 0 0\r\n0 0 0\r\n1 0 0\r\n";
    const bool gotRed = pose::readColorLut(redOnly, read, error);
    check(gotRed && read.title == "red only" && near3(read.at(glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(1.0f, 0.0f, 0.0f), 1.0e-6f) &&
              near3(read.at(glm::vec3(0.0f, 0.0f, 1.0f)), glm::vec3(0.0f), 1.0e-6f) &&
              near3(read.at(glm::vec3(0.25f, 1.0f, 1.0f)), glm::vec3(0.25f, 0.0f, 0.0f), 1.0e-6f),
          "the rows run with red fastest; a title, comments, blank lines and Windows line ends are read past", error);
    const bool marked = pose::readColorLut("\xEF\xBB\xBF" "LUT_3D_SIZE 2\nSOME_PROGRAMS_OWN_WORD 7\n" + redOnly.substr(redOnly.find("0 0 0")), read, error);
    check(marked && read.size == 2, "… as are a byte-order mark and a keyword this reader does not know", error);
    // A 1D table: three curves.
    const bool oneD = pose::readColorLut("LUT_1D_SIZE 3\n0 0 0\n0.25 0.25 0.25\n1 1 1\n", read, error);
    check(oneD && near3(read.at(glm::vec3(0.5f, 0.0f, 1.0f)), glm::vec3(0.25f, 0.0f, 1.0f), 1.0e-5f) &&
              near3(read.at(glm::vec3(0.75f)), glm::vec3(0.625f), 1.0e-5f),
          "a 1D table is a curve for each channel", numbers(read.at(glm::vec3(0.5f, 0.0f, 1.0f))));
    // Another input range: resampled over 0 to 1.
    const std::string wide = "LUT_3D_SIZE 2\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 2 2 2\n"
                             "0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n";
    const bool ranged = pose::readColorLut(wide, read, error);
    check(ranged && near3(read.at(glm::vec3(1.0f)), glm::vec3(0.5f), 1.0e-5f) && near3(read.at(glm::vec3(0.5f, 0.0f, 1.0f)), glm::vec3(0.25f, 0.0f, 0.5f), 1.0e-5f),
          "a table over another input range is the table it is over 0 to 1", numbers(read.at(glm::vec3(1.0f))));
    const bool clamped = pose::readColorLut("LUT_3D_SIZE 2\n-0.5 0 0\n1.5 0 0\n0 0 0\n1 0 0\n0 0 0\n1 0 0\n0 0 0\n1 0 0\n", read, error);
    check(clamped && read.at(glm::vec3(0.0f)).r == 0.0f && read.at(glm::vec3(1.0f, 0.0f, 0.0f)).r == 1.0f,
          "what a table gives is held to what a display shows");
    // Damaged files are refused, saying where.
    const auto refused = [&](const std::string& text, const char* words) {
        ColorLut    into;
        std::string why;
        return !pose::readColorLut(text, into, why) && into.empty() && why.find(words) != std::string::npos;
    };
    check(refused("", "no table size") && refused("hello there\n", "no table size"), "a file with no table size is no LUT");
    check(refused("LUT_3D_SIZE 2\n0 0 0\n", "1 rows where its size says 8"), "too few rows are refused, with both counts");
    check(refused("LUT_3D_SIZE 2\n0 0 0\n0 0\n", "line 3: expected three numbers") && refused("LUT_3D_SIZE 2\n0 0 0 0\n", "line 2"),
          "a row that is not three numbers is refused, with its line");
    check(refused("LUT_1D_SIZE 2\n0 0 0\n1 1 1\n1 1 1\n", "line 4: more rows"), "more rows than the size says are refused");
    check(refused("LUT_3D_SIZE 1\n0 0 0\n", "out of range") && refused("LUT_3D_SIZE 2.5\n", "not a whole number") &&
              refused("LUT_3D_SIZE 2\nLUT_3D_SIZE 2\n", "given twice") && refused("0 0 0\nLUT_3D_SIZE 2\n", "before the table's size"),
          "a size of one, a size that is no whole number, two sizes, and rows before the size are refused");
    check(refused("LUT_3D_SIZE 2\nDOMAIN_MAX 0 1 1\n0 0 0\n1 0 0\n0 0 0\n1 0 0\n0 0 0\n1 0 0\n0 0 0\n1 0 0\n", "input range is empty"),
          "an input range with nothing in it is refused");
}

void checkLutFiles() {
    checktool::section("color grading: a LUT file and its strength");
    const checktool::TempDir temp("cameralook-lut");
    if (!temp.valid()) {
        return;
    }
    const auto invert = [](const glm::vec3& in) { return glm::vec3(1.0f) - in; };
    const std::filesystem::path file = temp.path() / "invert.cube";
    const std::string           path = checktool::utf8(file);
    checktool::writeFile(file, cubeText(5, invert));
    std::string                           error = "unset";
    const std::shared_ptr<const ColorLut> first = pose::colorLutFor(path, &error);
    const std::shared_ptr<const ColorLut> again = pose::colorLutFor(path);
    check(first != nullptr && first == again && first->size == 5 && error.empty(), "a LUT file is read once and kept", error);
    checktool::writeFile(file, cubeText(9, invert));
    const std::shared_ptr<const ColorLut> changed = pose::colorLutFor(path);
    check(changed != nullptr && changed != first && changed->size == 9 && first->size == 5,
          "… until the file changes: then it is read again (and whoever holds the old table keeps it)");
    const std::filesystem::path bad = temp.path() / "bad.cube";
    checktool::writeFile(bad, "LUT_3D_SIZE 2\n0 0 0\n");
    check(pose::colorLutFor(checktool::utf8(bad), &error) == nullptr && error.find("rows") != std::string::npos,
          "a file that is no LUT gives none, and says why", error);
    check(pose::colorLutFor(checktool::utf8(temp.path() / "missing.cube"), &error) == nullptr && !error.empty() &&
              pose::colorLutFor(std::string(), &error) == nullptr && error.empty(),
          "a file that is not there gives none; no file named is no LUT and no fault");

    PostSettings post;
    post.lutPath = path;
    post.lutStrength = 0.5f;
    const CameraLook half = pose::cameraLookOf(nullptr, post);
    post.lutStrength = 1.0f;
    const CameraLook whole = pose::cameraLookOf(nullptr, post);
    post.lutStrength = 0.0f;
    const CameraLook none = pose::cameraLookOf(nullptr, post);
    post.lutStrength = 1.0f;
    post.lutPath = checktool::utf8(temp.path() / "missing.cube");
    const CameraLook lost = pose::cameraLookOf(nullptr, post);
    check(half.lut == changed && half.grades() && half.lutStrength == 0.5f && whole.grades() && !none.grades() && lost.lut == nullptr &&
              lost.lutStrength == 0.0f && !lost.grades() && !lost.any(),
          "a look carries its LUT and its strength; no strength, or a file that cannot be had, is no grade");
    const glm::vec3 color(0.25f, 0.5f, 0.75f);
    check(near3(pose::gradedDisplay(whole, color), glm::vec3(0.75f, 0.5f, 0.25f), 1.0e-5f) &&
              near3(pose::gradedDisplay(half, color), glm::vec3(0.5f), 1.0e-5f) && pose::gradedDisplay(none, color) == color,
          "the LUT Strength mixes the table's color with the picture's own", numbers(pose::gradedDisplay(half, color)));
    // The LUT comes after the adjustments: a picture made grey first comes out of an inverting
    // table as the inverse of that grey.
    CameraLook both = whole;
    both.saturation = 0.0f;
    const glm::vec3 out = pose::gradedDisplay(both, color);
    const float     luma = pose::colorcurves::luminance709(color.r, color.g, color.b);
    check(near3(out, glm::vec3(1.0f - luma), 1.0e-5f), "the LUT is applied to the adjusted picture", numbers(out));

    // On a picture, and a table that changes nothing changes nothing.
    checktool::writeFile(file, cubeText(17, [](const glm::vec3& in) { return in; }));
    post.lutPath = path;
    const CameraLook same = pose::cameraLookOf(nullptr, post);
    std::vector<float> picture(64u * 48u * 4u);
    for (int y = 0; y < 48; ++y) {
        for (int x = 0; x < 64; ++x) {
            float* p = at(picture, 64, x, y);
            p[0] = static_cast<float>(x) / 64.0f;
            p[1] = static_cast<float>(y) / 48.0f;
            p[2] = 0.3f;
            p[3] = 1.0f;
        }
    }
    std::vector<float> plain = picture;
    std::vector<float> toned = picture;
    pose::applyCameraLook(plain.data(), 64, 48, same);
    pose::applyCameraLook(toned.data(), 64, 48, same, true, nullptr, true);
    check(same.grades() && worstDifference(plain, picture) < 1.0e-4f && worstDifference(toned, picture) < 1.0e-3f,
          "a table that changes nothing leaves a picture as it was — a tone-mapped one too (there and back through the tone map)",
          numbers(worstDifference(plain, picture), worstDifference(toned, picture)));
}

void checkGradeOnPictures() {
    checktool::section("the grade on a picture");
    CameraLook look;
    look.saturation = 0.0f;
    look.contrast = 0.3f;
    std::vector<float> opaque = flat(24, 16, 0.2f, 0.1f, 0.05f, 1.0f);
    pose::applyCameraLook(opaque.data(), 24, 16, look);
    const float* o = at(opaque, 24, 5, 5);
    check(o[0] == o[1] && o[1] == o[2] && o[0] > 0.05f && o[0] < 0.2f && o[3] == 1.0f,
          "a picture made grey is grey, somewhere between its darkest and lightest channel, its coverage kept", numbers(o[0], o[1], o[2]));
    // The same color at half coverage (premultiplied): graded as what is there.
    std::vector<float> clear = flat(24, 16, 0.1f, 0.05f, 0.025f, 0.5f);
    pose::applyCameraLook(clear.data(), 24, 16, look);
    const float* c = at(clear, 24, 5, 5);
    check(nearly(c[0], o[0] * 0.5f, 1.0e-6f) && nearly(c[2], o[2] * 0.5f, 1.0e-6f) && c[3] == 0.5f,
          "a half-covered pixel is graded as the color that is there, not as a darker one", numbers(c[0], o[0] * 0.5f));
    CameraLook lifted;
    lifted.blacks = 1.0f;
    std::vector<float> empty = flat(24, 16, 0.0f, 0.0f, 0.0f, 0.0f);
    std::vector<float> black = flat(24, 16, 0.0f, 0.0f, 0.0f, 1.0f);
    pose::applyCameraLook(empty.data(), 24, 16, lifted);
    pose::applyCameraLook(black.data(), 24, 16, lifted);
    check(at(empty, 24, 3, 3)[0] == 0.0f && at(empty, 24, 3, 3)[3] == 0.0f && at(black, 24, 3, 3)[0] > 0.02f,
          "where a transparent picture holds nothing the grade adds nothing (lifted blacks lift what is black, not what is absent)",
          numbers(at(empty, 24, 3, 3)[0], at(black, 24, 3, 3)[0]));
    // Tone-mapped pictures are graded as they are SHOWN: the same slider is another change of light.
    CameraLook bright;
    bright.brightness = 0.5f;
    std::vector<float> shownPlain = flat(8, 8, 0.18f, 0.18f, 0.18f);
    std::vector<float> shownToned = shownPlain;
    pose::applyCameraLook(shownPlain.data(), 8, 8, bright);
    pose::applyCameraLook(shownToned.data(), 8, 8, bright, true, nullptr, true);
    const float expectPlain = pose::colorcurves::srgbToLinear(
        std::pow(pose::colorcurves::linearToSrgb(0.18f), std::exp2(-0.5f)));
    const float expectToned = pose::colorcurves::tonemapAcesInverse(pose::colorcurves::srgbToLinear(
        std::pow(pose::colorcurves::linearToSrgb(pose::colorcurves::tonemapAces(0.18f)), std::exp2(-0.5f))));
    check(nearly(at(shownPlain, 8, 2, 2)[0], expectPlain, 1.0e-5f) && nearly(at(shownToned, 8, 2, 2)[0], expectToned, 1.0e-4f) &&
              at(shownPlain, 8, 2, 2)[0] > 0.18f && at(shownToned, 8, 2, 2)[0] > 0.18f,
          "the grade works on the picture as it is shown: through the display curve, and through the tone map where the picture has one",
          numbers(at(shownPlain, 8, 2, 2)[0], at(shownToned, 8, 2, 2)[0]));
    std::vector<float> hot = flat(8, 8, 50.0f, 50.0f, 50.0f);
    pose::applyCameraLook(hot.data(), 8, 8, bright, true, nullptr, true);
    check(std::isfinite(at(hot, 8, 2, 2)[0]) && at(hot, 8, 2, 2)[0] > 1.0f, "a light far brighter than white comes out of a grade as white, and a number",
          numbers(at(hot, 8, 2, 2)[0], 0.0f));
    // The order: exposure before the grade.
    CameraLook both;
    both.exposure = 2.0f;
    both.contrast = 0.5f;
    CameraLook first;
    first.exposure = 2.0f;
    CameraLook second;
    second.contrast = 0.5f;
    std::vector<float> one = flat(8, 8, 0.1f, 0.2f, 0.05f);
    std::vector<float> two = one;
    pose::applyCameraLook(one.data(), 8, 8, both);
    pose::applyCameraLook(two.data(), 8, 8, first);
    pose::applyCameraLook(two.data(), 8, 8, second);
    check(worstDifference(one, two) < 1.0e-6f, "the exposure comes before the grade", numbers(worstDifference(one, two), 0.0f));
}

/// The root mean square distance of a picture's red from @p mean over the rows @p y0 to @p y1.
float deviation(const std::vector<float>& picture, int w, int y0, int y1, float mean, int channel = 0) {
    double sum = 0.0;
    for (int y = y0; y < y1; ++y) {
        for (int x = 0; x < w; ++x) {
            const float d = at(picture, w, x, y)[channel] - mean;
            sum += static_cast<double>(d * d);
        }
    }
    return static_cast<float>(std::sqrt(sum / static_cast<double>(w * (y1 - y0))));
}

void checkEnhancement() {
    checktool::section("image enhancement");
    // (Pictures 1080 pixels high: the enhancement's reach is in the pixels of such a picture.)
    const int h = 1080;
    {
        // SHARPNESS: an edge between a dark and a light half.
        const int          w = 64;
        std::vector<float> edge = flat(w, h, 0.2f, 0.2f, 0.2f, 1.0f);
        for (int y = 0; y < h; ++y) {
            for (int x = w / 2; x < w; ++x) {
                float* p = at(edge, w, x, y);
                p[0] = p[1] = p[2] = 0.6f;
            }
        }
        CameraLook look;
        look.sharpness = 1.0f;
        std::vector<float> sharp = edge;
        pose::applyCameraLook(sharp.data(), w, h, look);
        const float darkSide = at(sharp, w, w / 2 - 1, 500)[0];
        const float lightSide = at(sharp, w, w / 2, 500)[0];
        const float away = std::max(std::abs(at(sharp, w, 6, 500)[0] - 0.2f), std::abs(at(sharp, w, w - 7, 500)[0] - 0.6f));
        check(look.enhances() && !look.details() && look.any() && darkSide < 0.17f && lightSide > 0.66f && away < 1.0e-4f &&
                  at(sharp, w, w / 2, 500)[3] == 1.0f,
              "sharpening darkens the dark side of an edge and lightens the light side, and leaves what is flat alone",
              numbers(darkSide, lightSide, away));
        CameraLook wide = look;
        wide.sharpenRadius = 3.0f;
        std::vector<float> wider = edge;
        pose::applyCameraLook(wider.data(), w, h, wide);
        const float twoOut = std::abs(at(wider, w, w / 2 - 3, 500)[0] - 0.2f);
        const float twoOutNarrow = std::abs(at(sharp, w, w / 2 - 3, 500)[0] - 0.2f);
        check(twoOut > 0.005f && twoOutNarrow < 1.0e-4f, "a larger Sharpening Radius reaches further from the edge", numbers(twoOutNarrow, twoOut));
        CameraLook half = look;
        half.sharpness = 0.5f;
        std::vector<float> gentle = edge;
        pose::applyCameraLook(gentle.data(), w, h, half);
        check(at(gentle, w, w / 2, 500)[0] > 0.6f && at(gentle, w, w / 2, 500)[0] < lightSide, "half the Sharpness is less of it",
              numbers(at(gentle, w, w / 2, 500)[0], lightSide));
    }
    {
        // EDGE-AWARE: a SILHOUETTE — a dark backdrop against lit skin, forty times apart — is no
        // detail to draw out. Sharpened, textured or cleared at full strength, each side keeps
        // most of its own light (unbounded, the dark side went to a black line and the light
        // side to a white one), while a faint edge is still sharpened.
        const int          w = 96;
        const auto         stepPicture = [&](float dark, float light) {
            std::vector<float> picture = flat(w, h, dark, dark, dark, 1.0f);
            for (int y = 0; y < h; ++y) {
                for (int x = w / 2; x < w; ++x) {
                    float* p = at(picture, w, x, y);
                    p[0] = p[1] = p[2] = light;
                }
            }
            return picture;
        };
        float darkLeast = 1.0f;
        float lightMost = 0.0f;
        for (int which = 0; which < 3; ++which) {
            CameraLook look;
            look.sharpness = which == 0 ? 1.0f : 0.0f;
            look.texture = which == 1 ? 1.0f : 0.0f;
            look.clarity = which == 2 ? 1.0f : 0.0f;
            std::vector<float> silhouette = stepPicture(0.02f, 0.8f);
            pose::applyCameraLook(silhouette.data(), w, h, look);
            for (int x = 0; x < w; ++x) {
                const float v = at(silhouette, w, x, 500)[0];
                if (x < w / 2) {
                    darkLeast = std::min(darkLeast, v);
                } else {
                    lightMost = std::max(lightMost, v);
                }
            }
        }
        check(darkLeast > 0.02f * 0.7f && lightMost < 0.8f * 1.4f,
              "at a silhouette Sharpness, Texture and Clarity each draw no black or white line: both sides keep most of their light",
              numbers(darkLeast, 0.02f, lightMost));
        CameraLook sharpOnly;
        sharpOnly.sharpness = 1.0f;
        std::vector<float> faint = stepPicture(0.40f, 0.44f);
        pose::applyCameraLook(faint.data(), w, h, sharpOnly);
        const float faintDark = at(faint, w, w / 2 - 1, 500)[0];
        const float faintLight = at(faint, w, w / 2, 500)[0];
        check(faintDark < 0.40f - 0.008f && faintLight > 0.44f + 0.008f, "… while a faint edge is sharpened by half its own step and more",
              numbers(faintDark, faintLight, 0.04f));
    }
    {
        // TEXTURE: a fine checker's contrast.
        const int          w = 64;
        std::vector<float> fine(static_cast<std::size_t>(w) * h * 4u);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float* p = at(fine, w, x, y);
                p[0] = p[1] = p[2] = ((x / 2 + y / 2) % 2) != 0 ? 0.5f : 0.3f;
                p[3] = 1.0f;
            }
        }
        CameraLook more;
        more.texture = 1.0f;
        CameraLook less;
        less.texture = -1.0f;
        std::vector<float> rough = fine;
        std::vector<float> smoothed = fine;
        pose::applyCameraLook(rough.data(), w, h, more);
        pose::applyCameraLook(smoothed.data(), w, h, less);
        const float before = deviation(fine, w, 400, 600, 0.4f);
        const float up = deviation(rough, w, 400, 600, 0.4f);
        const float down = deviation(smoothed, w, 400, 600, 0.4f);
        check(more.details() && up > before * 1.1f && down < before * 0.9f, "Texture raises the contrast of fine detail, or lowers it",
              numbers(down, before, up));
        std::vector<float> flatPicture = flat(w, h, 0.4f, 0.3f, 0.2f, 1.0f);
        const std::vector<float> flatBefore = flatPicture;
        CameraLook               all;
        all.texture = 1.0f;
        all.clarity = 1.0f;
        all.sharpness = 1.0f;
        pose::applyCameraLook(flatPicture.data(), w, h, all);
        check(worstDifference(flatPicture, flatBefore) < 1.0e-4f, "a picture with no detail in it is left as it was",
              numbers(worstDifference(flatPicture, flatBefore), 0.0f));
    }
    {
        // CLARITY: the contrast across a broad edge.
        const int          w = 256;
        std::vector<float> broad = flat(w, h, 0.15f, 0.15f, 0.15f, 1.0f);
        for (int y = 0; y < h; ++y) {
            for (int x = w / 2; x < w; ++x) {
                float* p = at(broad, w, x, y);
                p[0] = p[1] = p[2] = 0.35f;
            }
        }
        CameraLook more;
        more.clarity = 1.0f;
        CameraLook less;
        less.clarity = -1.0f;
        std::vector<float> clear = broad;
        std::vector<float> hazy = broad;
        pose::applyCameraLook(clear.data(), w, h, more);
        pose::applyCameraLook(hazy.data(), w, h, less);
        const float across = at(clear, w, w / 2 + 10, 540)[0] - at(clear, w, w / 2 - 10, 540)[0];
        const float acrossLess = at(hazy, w, w / 2 + 10, 540)[0] - at(hazy, w, w / 2 - 10, 540)[0];
        check(across > 0.2f * 1.2f && acrossLess < 0.2f * 0.85f && acrossLess > 0.0f,
              "Clarity raises the contrast across a broad edge, or lowers it", numbers(acrossLess, 0.2f, across));
    }
    {
        // DEHAZE.
        const int  w = 64;
        const int  small = 64;
        CameraLook clear;
        clear.dehaze = 1.0f;
        CameraLook hazier;
        hazier.dehaze = -1.0f;
        std::vector<float> veiled = flat(w, small, 0.5f, 0.5f, 0.6f, 1.0f);
        std::vector<float> added = veiled;
        std::vector<float> black = flat(w, small, 0.0f, 0.0f, 0.0f, 1.0f);
        std::vector<float> halfCovered = flat(w, small, 0.25f, 0.25f, 0.3f, 0.5f);
        pose::applyCameraLook(veiled.data(), w, small, clear);
        pose::applyCameraLook(added.data(), w, small, hazier);
        pose::applyCameraLook(black.data(), w, small, clear);
        pose::applyCameraLook(halfCovered.data(), w, small, clear);
        const float* v = at(veiled, w, 30, 30);
        const float* a = at(added, w, 30, 30);
        const float* hc = at(halfCovered, w, 30, 30);
        check(nearly(v[0], 0.2f / 0.7f, 2.0e-3f) && nearly(v[2], 0.3f / 0.7f, 2.0e-3f) && v[2] / v[0] > 1.4f && v[3] == 1.0f,
              "Dehaze takes a veil off: the picture is darker and its colors further apart", numbers(v[0], v[1], v[2]));
        check(nearly(a[0], 0.7f, 1.0e-3f) && nearly(a[2], 0.76f, 1.0e-3f), "… and below zero adds one", numbers(a[0], a[1], a[2]));
        check(at(black, w, 30, 30)[0] == 0.0f && nearly(hc[0], v[0] * 0.5f, 2.0e-3f) && nearly(hc[2], v[2] * 0.5f, 2.0e-3f) && hc[3] == 0.5f,
              "what is black has no veil to lose; a half-covered pixel loses the veil of what is there", numbers(hc[0], v[0] * 0.5f));
    }
}

void checkGlow() {
    checktool::section("bloom & glare: softness, tint, halation");
    const int  w = 320;
    const int  h = 180;
    const auto scene = [&](float light) {
        std::vector<float> picture = flat(w, h, 0.02f, 0.02f, 0.02f, 1.0f);
        for (int y = h / 2 - 4; y < h / 2 + 4; ++y) {
            for (int x = w / 2 - 4; x < w / 2 + 4; ++x) {
                float* p = at(picture, w, x, y);
                p[0] = p[1] = p[2] = light;
            }
        }
        return picture;
    };
    /// What the glow of @p look adds beside the light (@p out pixels from its middle).
    const auto glowOf = [&](const CameraLook& look, float light, int out) {
        const std::vector<float> plain = scene(light);
        std::vector<float>       picture = plain;
        const pose::PictureBloom bloom = pose::makePictureBloom(picture.data(), w, h, look);
        pose::applyCameraLook(picture.data(), w, h, look, true, &bloom);
        const float* a = at(picture, w, w / 2 + out, h / 2);
        const float* b = at(plain, w, w / 2 + out, h / 2);
        return glm::vec3(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    // SOFTNESS: a light a little over the threshold.
    PostSettings post;
    post.bloomStrength = 1.0f;
    const CameraLook usual = pose::cameraLookOf(nullptr, post);
    post.bloomSoftness = 0.05f;
    const CameraLook hard = pose::cameraLookOf(nullptr, post);
    post.bloomSoftness = 1.0f;
    const CameraLook soft = pose::cameraLookOf(nullptr, post);
    const float      usualGlow = glowOf(usual, 1.3f, 7).r;
    const float      hardGlow = glowOf(hard, 1.3f, 7).r;
    const float      softGlow = glowOf(soft, 1.3f, 7).r;
    check(usual.bloomKnee == 1.0f && nearly(hard.bloomKnee, 0.1f, 1.0e-6f) && soft.bloomKnee == 2.0f && hardGlow > usualGlow * 3.0f &&
              softGlow < usualGlow * 0.5f && softGlow > 0.0f,
          "Bloom Softness: a hard bloom takes in all of a light just over the threshold, a soft one eases into it",
          numbers(softGlow, usualGlow, hardGlow));
    // TINT.
    CameraLook white;
    white.bloom = 1.0f;
    CameraLook tinted = white;
    tinted.bloomTint = glm::vec3(1.0f, 0.2f, 0.1f);
    const glm::vec3 plainGlow = glowOf(white, 12.0f, 8);
    const glm::vec3 tintedGlow = glowOf(tinted, 12.0f, 8);
    check(plainGlow.r > 0.05f && nearly(plainGlow.r, plainGlow.b, plainGlow.r * 0.01f) && nearly(tintedGlow.r, plainGlow.r, plainGlow.r * 0.01f) &&
              nearly(tintedGlow.g, plainGlow.g * 0.2f, plainGlow.r * 0.01f) && nearly(tintedGlow.b, plainGlow.b * 0.1f, plainGlow.r * 0.01f),
          "the Bloom Tint colors the glow (a white one leaves it the light's own color)", numbers(tintedGlow));
    {
        std::vector<float>       picture = scene(12.0f);
        const pose::PictureBloom plain = pose::makePictureBloom(picture.data(), w, h, white);
        const pose::PictureBloom colored = pose::makePictureBloom(picture.data(), w, h, tinted);
        check(plain.strength == white.bloom && colored.strength == 1.0f && !plain.empty() && !colored.empty(),
              "an untinted bloom with no halation is made as it always was");
    }
    // HALATION.
    CameraLook halo;
    halo.bloom = 0.0f;
    halo.halation = 1.0f;
    halo.halationRadius = 2.0f;
    halo.halationTint = glm::vec3(1.0f, 0.1f, 0.027f);
    const glm::vec3 haloGlow = glowOf(halo, 12.0f, 8);
    check(!halo.blooms() && halo.halates() && halo.glows() && haloGlow.r > 0.02f && nearly(haloGlow.g, haloGlow.r * 0.1f, haloGlow.r * 0.01f) &&
              haloGlow.b < haloGlow.g,
          "halation is a glow of its own color round what is bright, with the bloom off too", numbers(haloGlow));
    CameraLook wideHalo = halo;
    wideHalo.halationRadius = 6.0f;
    check(glowOf(wideHalo, 12.0f, 40).r > glowOf(halo, 12.0f, 40).r * 3.0f && glowOf(wideHalo, 12.0f, 40).r > 0.001f,
          "a larger Halation Radius carries it further", numbers(glowOf(halo, 12.0f, 40).r, glowOf(wideHalo, 12.0f, 40).r));
    CameraLook both = halo;
    both.bloom = 0.5f;
    CameraLook bloomOnly = white;
    bloomOnly.bloom = 0.5f;
    const glm::vec3 sum = glowOf(bloomOnly, 12.0f, 8) + haloGlow;
    const glm::vec3 together = glowOf(both, 12.0f, 8);
    check(near3(together, sum, sum.r * 0.01f), "bloom and halation together are the one and the other", numbers(together.r, sum.r));
    CameraLook off;
    off.bloom = 0.0f;
    std::vector<float> picture = scene(12.0f);
    check(!off.glows() && pose::makePictureBloom(picture.data(), w, h, off).empty(), "with neither, nothing is made");
    post = PostSettings();
    post.halationStrength = 0.6f;
    const CameraLook fromTab = pose::cameraLookOf(nullptr, post);
    check(fromTab.halates() && fromTab.halationTint.r > fromTab.halationTint.g * 5.0f && fromTab.halationRadius == 1.0f,
          "as made the halation is off, and red-orange once it is turned up");
}

void checkGrainCharacter() {
    checktool::section("film grain: roughness and color");
    const int w = 192;
    const int h = 108;
    PostSettings post;
    post.filmGrain = 0.6f;
    const CameraLook usual = pose::cameraLookOf(nullptr, post);
    post.grainRoughness = 1.0f;
    const CameraLook rough = pose::cameraLookOf(nullptr, post);
    post.grainRoughness = 0.0f;
    const CameraLook fine = pose::cameraLookOf(nullptr, post);
    const auto deviationOf = [&](const CameraLook& look, int channel) {
        std::vector<float> picture = flat(w, h, 0.5f, 0.5f, 0.5f, 1.0f);
        pose::applyCameraLook(picture.data(), w, h, look);
        return deviation(picture, w, 0, h, 0.5f, channel);
    };
    const float usualSpread = deviationOf(usual, 0);
    const float roughSpread = deviationOf(rough, 0);
    const float fineSpread = deviationOf(fine, 0);
    check(usual.grainPower == 1.0f && nearly(rough.grainPower, 0.5f, 1.0e-6f) && nearly(fine.grainPower, 2.0f, 1.0e-6f) &&
              roughSpread > usualSpread * 1.2f && fineSpread < usualSpread * 0.8f && fineSpread > 0.0f,
          "Grain Roughness: a rough grain has more strong grains, a smooth one fewer (the middle is the grain as it always was)",
          numbers(fineSpread, usualSpread, roughSpread));
    post.grainRoughness = 0.5f;
    post.coloredGrain = true;
    const CameraLook colored = pose::cameraLookOf(nullptr, post);
    std::vector<float> mono = flat(w, h, 0.5f, 0.5f, 0.5f, 0.75f);
    std::vector<float> hued = mono;
    pose::applyCameraLook(mono.data(), w, h, usual);
    pose::applyCameraLook(hued.data(), w, h, colored);
    int    differing = 0;
    bool   greyKept = true;
    bool   coverageKept = true;
    double monoLuma = 0.0;
    double huedLuma = 0.0;
    double mean = 0.0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float* m = at(mono, w, x, y);
            const float* c = at(hued, w, x, y);
            greyKept = greyKept && m[0] == m[1] && m[1] == m[2];
            coverageKept = coverageKept && c[3] == 0.75f;
            differing += (c[0] != c[1] && c[1] != c[2]) ? 1 : 0;
            const float lm = pose::colorcurves::luminance709(m[0], m[1], m[2]) - 0.5f;
            const float lc = pose::colorcurves::luminance709(c[0], c[1], c[2]) - 0.5f;
            monoLuma += static_cast<double>(lm * lm);
            huedLuma += static_cast<double>(lc * lc);
            mean += static_cast<double>(c[0] + c[1] + c[2]) / 3.0;
        }
    }
    mean /= static_cast<double>(w * h);
    check(colored.grainColored && !usual.grainColored && greyKept && coverageKept && differing > w * h * 9 / 10 &&
              nearly(at(hued, w, 9, 9)[0], at(mono, w, 9, 9)[0], 1.0e-6f),
          "Colored Grain: each channel has a grain of its own (the red's is the grey grain's), the coverage left alone");
    check(huedLuma < monoLuma * 0.75 && nearly(static_cast<float>(mean), 0.5f, 0.01f) &&
              nearly(deviation(hued, w, 0, h, 0.5f, 1), usualSpread, usualSpread * 0.1f),
          "… as strong in each channel, a little calmer in brightness, and no lighter or darker on the whole",
          numbers(static_cast<float>(std::sqrt(huedLuma / (w * h))), static_cast<float>(std::sqrt(monoLuma / (w * h))), static_cast<float>(mean)));
}

void checkHalves() {
    checktool::section("the halves a Cartoon render applies a look in");
    CameraLook look;
    look.distortion = 0.1f;
    look.vignette = 0.5f;
    look.exposure = 1.5f;
    look.contrast = 0.3f;
    look.sharpness = 0.5f;
    look.dehaze = 0.2f;
    look.grain = 0.3f;
    look.grainColored = true;
    look.grainPower = 0.7f;
    look.shadowTint = glm::vec3(0.1f, 0.0f, -0.1f);
    look.lut = std::make_shared<const ColorLut>(pose::identityColorLut(3));
    look.lutStrength = 0.4f;
    const CameraLook before = pose::lookBeforeMatte(look);
    const CameraLook after = pose::lookAfterMatte(look);
    check(before.warps() && !before.exposed() && !before.grades() && !before.enhances() && !before.grainy() && before.vignette == 0.0f &&
              before.lut == nullptr,
          "a transparent picture's two draws take the bend alone: no exposure, grade, LUT, enhancement or grain");
    check(!after.warps() && after.exposure == look.exposure && after.contrast == look.contrast && after.shadowTint == look.shadowTint &&
              after.lut == look.lut && after.lutStrength == look.lutStrength && after.sharpness == look.sharpness &&
              after.dehaze == look.dehaze && after.grain == look.grain && after.grainColored && after.grainPower == look.grainPower &&
              after.vignette == look.vignette,
          "… and the finished picture takes the rest");

    // A supersampled picture: with no grain the draw has the whole look.
    CameraLook calm = look;
    calm.grain = 0.0f;
    check(pose::lookWithoutGrain(calm) == calm && !pose::lookGrainAlone(calm).any(),
          "without a grain a supersampled picture's draw has the whole look, and nothing is left for after");
    // With one, the grade waits for the grain (it acts on the grainy picture).
    const CameraLook drawn = pose::lookWithoutGrain(look);
    const CameraLook last = pose::lookGrainAlone(look);
    check(!drawn.grainy() && !drawn.grades() && drawn.exposure == look.exposure && drawn.sharpness == look.sharpness &&
              drawn.vignette == look.vignette && drawn.warps() && last.grainy() && last.grades() && last.lut == look.lut &&
              !last.exposed() && !last.enhances() && !last.warps() && last.vignette == 0.0f,
          "with a grain the draw leaves the grain and the grade out, and the two go on afterwards");
    CameraLook plain = look; // (no bend: the two halves then read the same pixels)
    plain.distortion = 0.0f;
    std::vector<float> one(96u * 64u * 4u);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 96; ++x) {
            float* p = at(one, 96, x, y);
            p[0] = static_cast<float>(x) / 96.0f;
            p[1] = static_cast<float>(y) / 64.0f;
            p[2] = ((x / 8 + y / 8) % 2) != 0 ? 0.7f : 0.2f;
            p[3] = 1.0f;
        }
    }
    std::vector<float> two = one;
    pose::applyCameraLook(one.data(), 96, 64, plain);
    pose::applyCameraLook(two.data(), 96, 64, pose::lookWithoutGrain(plain));
    pose::applyCameraLook(two.data(), 96, 64, pose::lookGrainAlone(plain));
    check(worstDifference(one, two) < 1.0e-5f, "… and the two, one after the other, are the whole look", numbers(worstDifference(one, two), 0.0f));
}

} // namespace

void checkGradeAndFinish() {
    checkExposure();
    checkAdjustments();
    checkTints();
    checkLutReader();
    checkLutFiles();
    checkGradeOnPictures();
    checkEnhancement();
    checkGlow();
    checkGrainCharacter();
    checkHalves();
}
