// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_cameralook.cpp
 * @brief Checks of THE PICTURE'S LOOK (scene/cameralook.h) — the camera's white balance and
 *        fisheye, the scene's post processing (scene/postsettings.h) — and of the scene camera's
 *        own arithmetic that goes with it (scene/scenecamera.h) — no Qt, no device.
 *
 * What the Camera tab's White Balance & Color group and the Render window's Post Processing tab
 * promise, on pictures the tool makes: a camera and a scene as they are made change NOTHING (to
 * the bit; the bloom they have is made of light brighter than white alone); the white balance's gains are
 * exactly one at daylight, turn a picture blue when set to a tungsten lamp's light and warm when
 * set to shade's, and keep its luminance; a vignette darkens the corners and leaves the middle;
 * barrel and pincushion distortion move a pixel the way their names say, keep the frame filled,
 * and are undone by lensOutputUv (what a pick under a bent picture goes through); a fisheye draws
 * the angle its lens formula says, ends in a circle, and leaves its surround empty; chromatic
 * aberration parts the colours toward the edge and not at the middle; softness spreads a point;
 * a flare needs a light, and puts its ghosts across the picture's middle from it; the two halves
 * a transparent Cartoon render applies the look in (lookBeforeMatte / lookAfterMatte) add up to
 * the whole; FILM GRAIN roughens a picture without changing its light or its coverage, coarser
 * with its size, and goes on a supersampled picture after it is averaged down; BLOOM is the glow
 * of what is brighter than its threshold, as far as its radius and as strong as its strength
 * say, the same in a 4K picture as at 1080, and coverage in a transparent one. And the lens
 * formulas of scenecamera.h: a fisheye's field of view, the exposure
 * modes, the automatic shutter.
 *
 * The viewport applies the same look in a shader (shaders/composite.frag), which this tool cannot
 * run: tools/ikscripts/check_cameras.txt and render/camera.txt compare the two in the application.
 *
 * Registered with CTest (`ctest -R camera-look-check`). Exit code = number of failed checks.
 */

#include "cameralook.h"

#include "bloompasses.h"
#include "check_grade.h"

#include "checktool.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using pose::CameraLook;
using pose::PostSettings;
using pose::SceneCamera;

namespace {

using checktool::check;
using checktool::nearly;

std::string numbers(float a, float b, float c = 0.0f) {
    char text[96];
    std::snprintf(text, sizeof(text), "%.4f / %.4f / %.4f", static_cast<double>(a), static_cast<double>(b), static_cast<double>(c));
    return text;
}

/// A picture of @p w x @p h pixels, every pixel (r, g, b, a).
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

/// A picture with something to tell places apart by: a smooth ramp each way and a checker.
std::vector<float> patterned(int w, int h) {
    std::vector<float> picture(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float* p = picture.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u;
            p[0] = static_cast<float>(x) / static_cast<float>(w);
            p[1] = static_cast<float>(y) / static_cast<float>(h);
            p[2] = ((x / 8 + y / 8) % 2) != 0 ? 0.7f : 0.2f;
            p[3] = 1.0f;
        }
    }
    return picture;
}

const float* at(const std::vector<float>& picture, int w, int x, int y) {
    return picture.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u;
}

float luminance(const glm::vec3& c) {
    return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
}

void checkNoLook() {
    checktool::section("a camera as it is made");
    const SceneCamera fresh;
    const CameraLook  look = pose::cameraLookOf(&fresh, PostSettings());
    check(!look.any() && !look.warps() && !look.lens() && !look.balanced() && !look.grainy() &&
              look == pose::cameraLookOf(nullptr, PostSettings()),
          "a camera as it is made has no look of its own");
    const std::vector<float> before = patterned(64, 48);
    std::vector<float>       after = before;
    pose::applyCameraLook(after.data(), 64, 48, look);
    check(after == before, "… and its picture goes through unchanged, to the bit");
    glm::vec2 source;
    check(pose::lensSourceUv(look, 64.0f, 48.0f, glm::vec2(0.3f, 0.8f), source) && source == glm::vec2(0.3f, 0.8f),
          "… and every pixel is read where it stands");
}

void checkWhiteBalance() {
    checktool::section("white balance");
    const glm::vec3 daylight = pose::whiteBalanceGains(pose::kCameraDaylightK, 0.0f);
    check(daylight == glm::vec3(1.0f), "at 5500 K and no tint the gains are one, exactly", numbers(daylight.r, daylight.g, daylight.b));
    const glm::vec3 tungsten = pose::whiteBalanceGains(3200.0f, 0.0f);
    check(tungsten.b > 1.5f && tungsten.r < 0.8f && tungsten.b > tungsten.g && tungsten.g > tungsten.r,
          "set to a tungsten lamp's light (3200 K) a daylight scene turns blue", numbers(tungsten.r, tungsten.g, tungsten.b));
    const glm::vec3 shade = pose::whiteBalanceGains(7500.0f, 0.0f);
    check(shade.r > 1.05f && shade.b < 0.9f && shade.r > shade.g && shade.g > shade.b,
          "set to shade (7500 K) it turns warm", numbers(shade.r, shade.g, shade.b));
    bool kept = true;
    bool ordered = true;
    float lastBlue = 1.0e9f;
    for (float kelvin = pose::kCameraTemperatureMin; kelvin <= pose::kCameraTemperatureMax; kelvin += 100.0f) {
        const glm::vec3 gains = pose::whiteBalanceGains(kelvin, 0.0f);
        // (The clamp at the range's warm end holds the blue gain to 8: the luminance is kept only
        // where no gain was cut.)
        if (gains.b < 7.99f) {
            kept = kept && nearly(luminance(gains), 1.0f, 2.0e-3f);
        }
        ordered = ordered && gains.b <= lastBlue + 1.0e-4f;
        lastBlue = gains.b;
    }
    check(kept, "the gains keep the picture's luminance at every temperature");
    check(ordered, "the higher the temperature the less blue, all the way");
    const glm::vec3 magenta = pose::whiteBalanceGains(pose::kCameraDaylightK, 1.0f);
    const glm::vec3 green = pose::whiteBalanceGains(pose::kCameraDaylightK, -1.0f);
    check(magenta.g < magenta.r && magenta.g < magenta.b && nearly(magenta.r, magenta.b, 1.0e-5f) && green.g > green.r,
          "tint: toward magenta is less green, toward green more", numbers(magenta.r, magenta.g, green.g));

    // On a picture: the colours by the gains, the coverage as it was.
    CameraLook look;
    look.whiteBalance = tungsten;
    std::vector<float> picture = flat(16, 16, 0.5f, 0.5f, 0.5f, 0.25f);
    pose::applyCameraLook(picture.data(), 16, 16, look);
    const float* p = at(picture, 16, 5, 9);
    check(nearly(p[0], 0.5f * tungsten.r, 1.0e-6f) && nearly(p[1], 0.5f * tungsten.g, 1.0e-6f) &&
              nearly(p[2], 0.5f * tungsten.b, 1.0e-6f) && p[3] == 0.25f,
          "a picture is multiplied by the gains, its coverage left alone");

    // The presets are temperatures of the range, Daylight the default.
    bool presets = pose::kCameraWhiteBalances[pose::kCameraWhiteBalanceDaylight].kelvin == pose::kCameraDaylightK;
    for (int i = 0; i < pose::kCameraWhiteBalanceCount; ++i) {
        const float kelvin = pose::kCameraWhiteBalances[i].kelvin;
        presets = presets && kelvin >= pose::kCameraTemperatureMin && kelvin <= pose::kCameraTemperatureMax &&
                  pose::cameraWhiteBalanceRow(kelvin) == i;
    }
    check(presets && pose::cameraWhiteBalanceRow(4321.0f) == -1,
          "every preset is a temperature of the range and is found again by it; another temperature is custom");
}

void checkVignette() {
    checktool::section("vignette");
    CameraLook look;
    look.vignette = 0.8f;
    look.vignetteRadius = 0.75f;
    look.vignetteSoftness = 0.5f;
    const int          w = 96;
    const int          h = 64;
    std::vector<float> picture = flat(w, h, 1.0f, 1.0f, 1.0f, 1.0f);
    pose::applyCameraLook(picture.data(), w, h, look);
    const float middle = at(picture, w, w / 2, h / 2)[0];
    const float corner = at(picture, w, 0, 0)[0];
    const float side = at(picture, w, 0, h / 2)[0];
    check(nearly(middle, 1.0f, 1.0e-4f), "the middle keeps its light", numbers(middle, side, corner));
    check(corner < side && side < middle && corner < 0.45f && corner > 0.15f, "the corners are the darkest, by the strength",
          numbers(middle, side, corner));
    check(at(picture, w, 0, 0)[3] == 1.0f, "the coverage is not darkened");
    // A hard edge: a small radius and no softness is a dark frame round a bright disc.
    look.vignetteRadius = 0.5f;
    look.vignetteSoftness = 0.01f;
    look.vignette = 1.0f;
    picture = flat(w, h, 1.0f, 1.0f, 1.0f, 1.0f);
    pose::applyCameraLook(picture.data(), w, h, look);
    check(nearly(at(picture, w, w / 2, h / 2)[0], 1.0f, 1.0e-4f) && at(picture, w, 2, 2)[0] < 0.01f,
          "radius and softness: a small, hard vignette is black outside its circle");
}

void checkDistortion() {
    checktool::section("lens distortion");
    PostSettings post;
    post.bloomStrength = 0.0f; // (the lens alone: the look's bloom is another section's)
    post.distortion = 1.0f;
    const CameraLook barrel = pose::cameraLookOf(nullptr, post);
    post.distortion = -1.0f;
    const CameraLook pincushion = pose::cameraLookOf(nullptr, post);
    check(nearly(barrel.distortion, pose::kDistortionBarrel, 1.0e-6f) && nearly(pincushion.distortion, -pose::kDistortionPincushion, 1.0e-6f) &&
              barrel.warps() && pincushion.warps(),
          "the dial's ends are the barrel and the pincushion coefficients");

    const float w = 1600.0f;
    const float h = 900.0f;
    glm::vec2   source;
    // Barrel: the middle swells — a pixel half way out reads nearer the middle than it stands.
    const glm::vec2 halfway(0.75f, 0.5f);
    bool            ok = pose::lensSourceUv(barrel, w, h, halfway, source);
    check(ok && source.x < halfway.x - 0.01f && nearly(source.y, 0.5f, 1.0e-6f), "barrel: a pixel half way out reads nearer the middle",
          numbers(halfway.x, source.x));
    ok = pose::lensSourceUv(barrel, w, h, glm::vec2(1.0f, 1.0f), source);
    check(ok && nearly(source.x, 1.0f, 1.0e-5f) && nearly(source.y, 1.0f, 1.0e-5f), "barrel: the corners keep their place (the frame stays filled)",
          numbers(source.x, source.y));
    // Pincushion: the other way; the middles of the shorter sides keep their place.
    ok = pose::lensSourceUv(pincushion, w, h, glm::vec2(0.5f, 0.25f), source);
    const float inner = source.y;
    ok = ok && pose::lensSourceUv(pincushion, w, h, glm::vec2(0.5f, 0.0f), source);
    check(ok && inner < 0.25f - 0.002f && nearly(source.y, 0.0f, 1.0e-5f),
          "pincushion: a pixel reads further out than it stands, and the middle of a shorter side keeps its place", numbers(inner, source.y));
    bool inside = true;
    for (int i = 0; i <= 20 && inside; ++i) {
        const float t = static_cast<float>(i) / 20.0f;
        for (const glm::vec2 edge : {glm::vec2(t, 0.0f), glm::vec2(t, 1.0f), glm::vec2(0.0f, t), glm::vec2(1.0f, t)}) {
            inside = inside && pose::lensSourceUv(barrel, w, h, edge, source) && source.x >= -1.0e-5f && source.x <= 1.0f + 1.0e-5f &&
                     source.y >= -1.0e-5f && source.y <= 1.0f + 1.0e-5f;
        }
    }
    check(inside, "barrel: no pixel of the frame reads from outside the picture");
    ok = pose::lensSourceUv(barrel, w, h, glm::vec2(0.5f), source);
    check(ok && source == glm::vec2(0.5f), "the picture's middle stays where it is");

    // The way back (a point of the scene to where the bent picture shows it), over the frame.
    float worst = 0.0f;
    int   lost = 0;
    for (const CameraLook& look : {barrel, pincushion}) {
        for (int y = 0; y <= 18; ++y) {
            for (int x = 0; x <= 32; ++x) {
                const glm::vec2 uv(static_cast<float>(x) / 32.0f, static_cast<float>(y) / 18.0f);
                glm::vec2       back;
                if (!pose::lensSourceUv(look, w, h, uv, source)) {
                    ++lost;
                    continue;
                }
                if (source.x < 0.0f || source.x > 1.0f || source.y < 0.0f || source.y > 1.0f) {
                    continue; // (pincushion's corners read from outside the picture: nothing to find back)
                }
                if (!pose::lensOutputUv(look, w, h, source, back)) {
                    ++lost;
                    continue;
                }
                worst = std::max(worst, std::max(std::abs(back.x - uv.x) * w, std::abs(back.y - uv.y) * h));
            }
        }
    }
    check(lost == 0 && worst < 0.02f, "lensOutputUv undoes lensSourceUv to a fiftieth of a pixel over the frame",
          numbers(worst, static_cast<float>(lost)));

    // On a picture: a vertical line right of the middle is drawn further out by barrel.
    const int          pw = 200;
    const int          ph = 100;
    std::vector<float> picture = flat(pw, ph, 0.0f, 0.0f, 0.0f, 1.0f);
    for (int y = 0; y < ph; ++y) {
        picture[(static_cast<std::size_t>(y) * pw + 140u) * 4u] = 1.0f;
    }
    pose::applyCameraLook(picture.data(), pw, ph, barrel);
    int brightest = 0;
    for (int x = 0; x < pw; ++x) {
        if (at(picture, pw, x, ph / 2)[0] > at(picture, pw, brightest, ph / 2)[0]) {
            brightest = x;
        }
    }
    check(brightest > 142, "barrel on a picture: a line right of the middle is drawn further out", numbers(140.0f, static_cast<float>(brightest)));
}

void checkFisheye() {
    checktool::section("fisheye");
    SceneCamera camera;
    camera.projection = pose::CameraProjection::Fisheye;
    camera.sensorWidthMm = 36.0f;
    camera.focalLengthMm = 16.0f;
    // The lens formula: an equisolid fisheye, r = 2 f sin(theta / 2) across the sensor's width.
    const float fov = pose::cameraFieldOfView(camera);
    check(nearly(fov, 4.0f * std::asin(36.0f / (4.0f * 16.0f)), 1.0e-5f), "a 16 mm fisheye on a full-frame sensor sees 137 degrees",
          numbers(fov * 57.29578f, 0.0f));
    check(nearly(pose::cameraFocalLengthFor(fov, 36.0f, pose::CameraProjection::Fisheye), 16.0f, 1.0e-3f),
          "… and the focal length is found again from that field of view");
    camera.focalLengthMm = 8.0f;
    check(pose::cameraFieldOfView(camera) > 6.2831f, "an 8 mm fisheye sees all the way round (360 degrees)");
    check(pose::fisheyeSourceTan(SceneCamera()) == 0.0f, "a lens that is no fisheye has no source picture to bend");

    camera.focalLengthMm = 16.0f;
    const CameraLook look = pose::cameraLookOf(&camera, PostSettings());
    check(nearly(look.fisheyeShare, 36.0f / (4.0f * 16.0f), 1.0e-6f) && look.fisheyeSourceTan > 0.0f &&
              look.fisheyeSourceTan <= pose::kFisheyeSourceTanMost && look.warps(),
          "the look carries the lens's share and a source no wider than the widest there is", numbers(look.fisheyeShare, look.fisheyeSourceTan));
    const float w = 1000.0f;
    const float h = 1000.0f;
    glm::vec2   source;
    bool        ok = pose::lensSourceUv(look, w, h, glm::vec2(0.5f), source);
    check(ok && nearly(source.x, 0.5f, 1.0e-6f) && nearly(source.y, 0.5f, 1.0e-6f), "the lens's axis stays in the picture's middle");
    // A pixel at radius r (lens units) shows the direction theta with sin(theta / 2) = r x share,
    // which the perspective source holds at tan(theta) / sourceTan.
    const float r = 0.4f;
    ok = pose::lensSourceUv(look, w, h, glm::vec2(0.5f + 0.5f * r, 0.5f), source);
    const float theta = 2.0f * std::asin(r * look.fisheyeShare);
    const float expected = 0.5f + 0.5f * std::tan(theta) / look.fisheyeSourceTan;
    check(ok && nearly(source.x, expected, 1.0e-5f) && nearly(source.y, 0.5f, 1.0e-6f),
          "a pixel shows the direction the lens formula says", numbers(source.x, expected));
    glm::vec2 back(0.0f);
    ok = ok && pose::lensOutputUv(look, w, h, source, back);
    check(ok && nearly(back.x, 0.5f + 0.5f * r, 2.0e-5f), "… and that direction is found again in the bent picture", numbers(back.x, 0.5f + 0.5f * r));

    // A very wide fisheye ends in a CIRCLE: the same radius every way round, nothing beyond it.
    camera.focalLengthMm = 8.0f;
    const CameraLook wide = pose::cameraLookOf(&camera, PostSettings());
    const auto       edgeAlong = [&](const glm::vec2& direction, float pw, float ph) {
        float last = 0.0f;
        for (int i = 0; i < 2000; ++i) {
            const float     t = static_cast<float>(i) / 2000.0f;
            const glm::vec2 uv = glm::vec2(0.5f) + direction * t * 0.5f / glm::vec2(pw / std::max(pw, ph), ph / std::max(pw, ph));
            if (uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f || !pose::lensSourceUv(wide, pw, ph, uv, source)) {
                break;
            }
            last = t;
        }
        return last;
    };
    const float across = edgeAlong(glm::vec2(1.0f, 0.0f), 1000.0f, 1000.0f);
    const float up = edgeAlong(glm::vec2(0.0f, 1.0f), 1000.0f, 1000.0f);
    const float diagonal = edgeAlong(glm::vec2(0.70710678f, 0.70710678f), 1000.0f, 1000.0f);
    check(across > 0.3f && across < 0.99f && nearly(across, up, 2.0e-3f) && nearly(across, diagonal, 2.0e-3f),
          "an 8 mm fisheye's picture ends in a circle: as far across, up and along the diagonal", numbers(across, up, diagonal));
    check(!pose::lensSourceUv(wide, 1000.0f, 1000.0f, glm::vec2(0.02f, 0.02f), source) &&
              !pose::lensOutputUv(wide, 1000.0f, 1000.0f, glm::vec2(1.5f, 0.5f), back),
          "outside it nothing is read, and a point outside the source is seen nowhere");

    // On a picture: the surround is empty (colour and coverage), the middle is the picture.
    const int          pw = 120;
    const int          ph = 120;
    std::vector<float> picture = flat(pw, ph, 0.6f, 0.5f, 0.4f, 1.0f);
    pose::applyCameraLook(picture.data(), pw, ph, wide);
    const float* corner = at(picture, pw, 1, 1);
    const float* middle = at(picture, pw, pw / 2, ph / 2);
    check(corner[0] == 0.0f && corner[3] == 0.0f && nearly(middle[0], 0.6f, 1.0e-4f) && middle[3] == 1.0f,
          "on a picture the surround is empty and the middle is the picture");
    std::vector<float> kept = flat(pw, ph, 0.6f, 0.5f, 0.4f, 1.0f);
    pose::applyCameraLook(kept.data(), pw, ph, wide, /*bendFisheye=*/false);
    check(at(kept, pw, 1, 1)[3] == 1.0f, "… unless the picture came bent already (bendFisheye off)");
    pose::clearLensSurround(kept.data(), pw, ph, wide);
    bool same = true;
    for (int y = 0; y < ph && same; ++y) {
        for (int x = 0; x < pw; ++x) {
            same = same && (at(kept, pw, x, y)[3] == 0.0f) == (at(picture, pw, x, y)[3] == 0.0f);
        }
    }
    check(same && at(kept, pw, 1, 1)[3] == 0.0f, "clearLensSurround empties exactly the surround the lens leaves");

    // A picture averaged down from 4 x 4 samples a pixel, of which the surround's were solid
    // black in a difference matte (coverage 1, no colour): clear picture inside the circle.
    // Along the circle's edge a pixel holds some of each, and gives the surround's share back.
    std::vector<float> matte(static_cast<std::size_t>(pw) * ph * 4u, 0.0f);
    for (int i = 0; i < pw * ph; ++i) {
        matte[4u * static_cast<std::size_t>(i) + 3u] = 1.0f; // (as if every sample were surround)
    }
    const int sub = 4;
    for (int y = 0; y < ph; ++y) {
        for (int x = 0; x < pw; ++x) {
            int inside = 0;
            for (int sy = 0; sy < sub; ++sy) {
                for (int sx = 0; sx < sub; ++sx) {
                    glm::vec2 from;
                    inside += pose::lensSourceUv(wide, static_cast<float>(pw), static_cast<float>(ph),
                                                 glm::vec2((static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) / sub) / pw,
                                                           (static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) / sub) / ph),
                                                 from)
                                  ? 1
                                  : 0;
                }
            }
            // (inside the circle the scene is clear here: no coverage, no colour)
            matte[4u * (static_cast<std::size_t>(y) * pw + x) + 3u] = 1.0f - static_cast<float>(inside) / (sub * sub);
        }
    }
    int   edgePixels = 0;
    float mostLeft = 0.0f;
    for (int i = 0; i < pw * ph; ++i) {
        const float a = matte[4u * static_cast<std::size_t>(i) + 3u];
        edgePixels += (a > 0.0f && a < 1.0f) ? 1 : 0;
    }
    std::vector<float> plain = matte;
    pose::clearLensSurround(matte.data(), pw, ph, wide, sub);
    pose::clearLensSurround(plain.data(), pw, ph, wide);
    float mostLeftPlain = 0.0f;
    for (int i = 0; i < pw * ph; ++i) {
        mostLeft = std::max(mostLeft, matte[4u * static_cast<std::size_t>(i) + 3u]);
        mostLeftPlain = std::max(mostLeftPlain, plain[4u * static_cast<std::size_t>(i) + 3u]);
    }
    check(edgePixels > 50 && mostLeft < 1.0e-5f, "a supersampled matte's circle has no dark rim: the edge pixels give the surround's share back",
          numbers(static_cast<float>(edgePixels), mostLeft, mostLeftPlain));
}

void checkChromaticAndSoftness() {
    checktool::section("chromatic aberration and softness");
    const int w = 200;
    const int h = 100;
    // A white line near the right edge, and one through the middle.
    std::vector<float> picture = flat(w, h, 0.0f, 0.0f, 0.0f, 1.0f);
    for (int y = 0; y < h; ++y) {
        for (const int x : {100, 180}) {
            float* p = picture.data() + (static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4u;
            p[0] = p[1] = p[2] = 1.0f;
        }
    }
    CameraLook look;
    look.chromatic = pose::kChromaticMost;
    std::vector<float> fringed = picture;
    pose::applyCameraLook(fringed.data(), w, h, look);
    const auto centreOf = [&](const std::vector<float>& from, int channel, int x0, int x1) {
        float sum = 0.0f;
        float weight = 0.0f;
        for (int x = x0; x <= x1; ++x) {
            const float v = at(from, w, x, h / 2)[channel];
            sum += v * static_cast<float>(x);
            weight += v;
        }
        return weight > 0.0f ? sum / weight : -1.0f;
    };
    const float red = centreOf(fringed, 0, 170, 190);
    const float green = centreOf(fringed, 1, 170, 190);
    const float blue = centreOf(fringed, 2, 170, 190);
    check(nearly(green, 180.0f, 0.01f) && red < green - 0.3f && blue > green + 0.3f,
          "toward the edge red is drawn a little further in and blue a little further out, green where it was", numbers(red, green, blue));
    check(nearly(centreOf(fringed, 0, 95, 105), centreOf(fringed, 2, 95, 105), 0.05f), "… and at the picture's middle the colours stay together",
          numbers(centreOf(fringed, 0, 95, 105), centreOf(fringed, 2, 95, 105)));

    // Softness: a point's light spreads to its neighbours, and stays a point underneath.
    std::vector<float> point = flat(w, h, 0.0f, 0.0f, 0.0f, 1.0f);
    {
        float* p = point.data() + (static_cast<std::size_t>(h / 2) * w + static_cast<std::size_t>(w / 2)) * 4u;
        p[0] = p[1] = p[2] = 10.0f;
    }
    CameraLook soft;
    soft.softness = 1.0f;
    std::vector<float> glowing = point;
    pose::applyCameraLook(glowing.data(), w, h, soft);
    const float peak = at(glowing, w, w / 2, h / 2)[1];
    const float beside = at(glowing, w, w / 2 + 2, h / 2)[1];
    const float farOff = at(glowing, w, w / 2 + 40, h / 2)[1];
    check(peak < 10.0f && peak > 10.0f * (1.0f - pose::kSoftnessMix) && beside > 0.0f && farOff == 0.0f,
          "softness: a point keeps a sharp core and gains a glow round it, and nothing far off", numbers(peak, beside, farOff));
}

void checkFlare() {
    checktool::section("lens flare");
    const int  w = 200;
    const int  h = 200;
    CameraLook look;
    look.flare = 1.0f;
    // A picture with no light over the threshold: nothing is added.
    std::vector<float> dim = patterned(w, h);
    for (float& value : dim) {
        value *= 0.5f; // (nothing brighter than 0.5: under the luminance a light begins to flare at)
    }
    std::vector<float>       flared = dim;
    pose::applyCameraLook(flared.data(), w, h, look);
    check(flared == dim, "a picture with no bright light in it gets no flare, to the bit");
    // A bright light up and left of the middle: light appears across the middle from it.
    std::vector<float> lit = flat(w, h, 0.05f, 0.05f, 0.05f, 1.0f);
    for (int y = 76; y < 84; ++y) {
        for (int x = 76; x < 84; ++x) {
            float* p = lit.data() + (static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4u;
            p[0] = p[1] = p[2] = 6.0f;
        }
    }
    std::vector<float> withFlare = lit;
    pose::applyCameraLook(withFlare.data(), w, h, look);
    float added = 0.0f;
    float addedAcross = 0.0f;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float gain = at(withFlare, w, x, y)[1] - at(lit, w, x, y)[1];
            added += std::max(gain, 0.0f);
            if (x > w / 2 && y > h / 2) {
                addedAcross += std::max(gain, 0.0f);
            }
        }
    }
    check(added > 1.0f && addedAcross > 0.5f * added, "a bright light adds ghosts, most of them across the picture's middle from it",
          numbers(added, addedAcross));
    CameraLook half = look;
    half.flare = 0.5f;
    std::vector<float> halfFlare = lit;
    pose::applyCameraLook(halfFlare.data(), w, h, half);
    float addedHalf = 0.0f;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            addedHalf += std::max(at(halfFlare, w, x, y)[1] - at(lit, w, x, y)[1], 0.0f);
        }
    }
    check(nearly(addedHalf, 0.5f * added, 0.01f * added), "half the dial is half the flare", numbers(added, addedHalf));
}

void checkMatteHalves() {
    checktool::section("the look in two halves (a transparent Cartoon render)");
    SceneCamera camera;
    camera.temperatureK = 4000.0f;
    camera.tint = 0.3f;
    PostSettings post;
    post.distortion = 0.6f;
    post.chromaticAberration = 0.5f;
    post.vignetteStrength = 0.7f;
    post.lensSoftness = 0.4f;
    post.lensFlare = 0.8f;
    post.filmGrain = 0.3f;
    const CameraLook look = pose::cameraLookOf(&camera, post);
    const CameraLook before = pose::lookBeforeMatte(look);
    const CameraLook after = pose::lookAfterMatte(look);
    check(before.whiteBalance == glm::vec3(1.0f) && before.vignette == 0.0f && before.flare == 0.0f && before.distortion == look.distortion &&
              before.chromatic == look.chromatic && before.softness == look.softness && before.grain == 0.0f,
          "before the matte: the bend, the fringes and the softness — nothing that tints or darkens a backdrop");
    check(!after.warps() && after.chromatic == 0.0f && after.softness == 0.0f && after.whiteBalance == look.whiteBalance &&
              after.vignette == look.vignette && after.flare == look.flare && after.grain == look.grain,
          "after it: the white balance, the vignette, the flare and the grain");
    // Without a flare (which reads the picture it is given) the two halves are the whole.
    CameraLook plain = look;
    plain.flare = 0.0f;
    const int          w = 96;
    const int          h = 64;
    std::vector<float> whole = patterned(w, h);
    std::vector<float> halves = whole;
    pose::applyCameraLook(whole.data(), w, h, plain);
    pose::applyCameraLook(halves.data(), w, h, pose::lookBeforeMatte(plain));
    pose::applyCameraLook(halves.data(), w, h, pose::lookAfterMatte(plain));
    float worst = 0.0f;
    for (std::size_t i = 0; i < whole.size(); ++i) {
        worst = std::max(worst, std::abs(whole[i] - halves[i]));
    }
    check(worst < 1.0e-5f, "the two halves, one after the other, are the whole look", numbers(worst, 0.0f));
}

void checkCamera() {
    checktool::section("the camera's own arithmetic");
    SceneCamera camera;
    check(camera.projection == pose::CameraProjection::Perspective && camera.exposureMode == pose::CameraExposure::Automatic &&
              camera.temperatureK == 5500.0f && pose::cameraExposureFactor(camera) == 1.0f,
          "a new camera: a perspective lens, automatic exposure, daylight, no change of brightness");
    // Automatic: the compensation alone. Manual: against f/2.8, 1/125 s, ISO 100.
    camera.exposureCompensation = 1.0f;
    camera.fStop = 8.0f;
    camera.iso = 800.0f;
    check(nearly(pose::cameraExposureFactor(camera), 2.0f, 1.0e-5f), "Automatic: the compensation alone decides (one stop is twice the light)");
    camera.exposureMode = pose::CameraExposure::Manual;
    camera.exposureCompensation = 0.0f;
    camera.fStop = 2.8f;
    camera.shutterSpeed = 125.0f;
    camera.iso = 100.0f;
    check(nearly(pose::cameraExposureFactor(camera), 1.0f, 1.0e-5f), "Manual at f/2.8, 1/125 s, ISO 100 changes nothing");
    camera.iso = 200.0f;
    const float doubled = pose::cameraExposureFactor(camera);
    camera.iso = 100.0f;
    camera.shutterSpeed = 250.0f;
    const float halved = pose::cameraExposureFactor(camera);
    camera.shutterSpeed = 125.0f;
    camera.fStop = 4.0f;
    const float stopped = pose::cameraExposureFactor(camera);
    check(nearly(doubled, 2.0f, 1.0e-4f) && nearly(halved, 0.5f, 1.0e-4f) && nearly(stopped, 2.8f * 2.8f / 16.0f, 1.0e-4f),
          "Manual: twice the ISO is twice the light, half the shutter time half, a smaller opening less", numbers(doubled, halved, stopped));
    // Aperture Priority: the camera picks the shutter, so the aperture and the ISO change nothing.
    camera.exposureMode = pose::CameraExposure::AperturePriority;
    camera.fStop = 11.0f;
    camera.iso = 1600.0f;
    check(nearly(pose::cameraExposureFactor(camera), 1.0f, 1.0e-5f), "Aperture Priority: the brightness does not follow the aperture or the ISO");
    const float shutterWide = pose::cameraAutoShutter(camera);
    camera.fStop = 5.6f;
    const float shutterOpen = pose::cameraAutoShutter(camera);
    check(shutterOpen > shutterWide * 3.5f && shutterOpen < shutterWide * 4.2f,
          "… and the shutter it picks is four times shorter for an opening two stops larger", numbers(shutterWide, shutterOpen));
    // The limits a hand-edited project meets.
    camera.temperatureK = 100.0f;
    camera.tint = 9.0f;
    const SceneCamera clamped = pose::clampedCamera(camera);
    check(clamped.temperatureK == pose::kCameraTemperatureMin && clamped.tint == 1.0f, "numbers out of range are brought in");
}

void checkPostSettings() {
    checktool::section("the post processing's settings");
    check(pose::kPostFieldCount == 32 && std::string(pose::kPostFields[0].key) == "exposure" &&
              std::string(pose::kPostFields[10].key) == "lutStrength" && std::string(pose::kPostFields[11].key) == "distortion" &&
              std::string(pose::kPostFields[18].key) == "bloomStrength" && std::string(pose::kPostFields[24].key) == "sharpness" &&
              std::string(pose::kPostFields[31].key) == "grainRoughness",
          "thirty-two numbers, in the tab's order: the color adjustments, the grading, the lens effects, the glow, the enhancement, the grain");
    check(pose::kPostColorCount == 5 && std::string(pose::kPostColors[0].key) == "shadowTint" &&
              std::string(pose::kPostColors[4].key) == "halationTint" && pose::postColor("bloomTint") != nullptr &&
              pose::postColor("bloomTint")->member == &PostSettings::bloomTint && pose::postColor("bloomStrength") == nullptr,
          "five colors, found by their keys: the three tints, the bloom's and the halation's");
    const pose::PostField* radius = pose::postField("bloomRadius");
    check(radius != nullptr && radius->member == &PostSettings::bloomRadius && pose::postField("nothing") == nullptr,
          "a setting is found by its key, and a word that is none is not");
    const CameraLook look = pose::cameraLookOf(nullptr, PostSettings());
    check(!look.any() && !look.warps() && look.blooms() && nearly(look.bloom, 0.35f, 1.0e-6f) && look.bloomRadius == 1.0f &&
              look.bloomThreshold == 1.0f,
          "as made: no lens effect, no grain, and the bloom the viewport always had",
          numbers(look.bloom, look.bloomRadius, look.bloomThreshold));
    check(!look.exposed() && !look.grades() && !look.enhances() && !look.details() && !look.halates() && look.exposure == 1.0f &&
              look.bloomKnee == 1.0f && look.bloomTint == glm::vec3(1.0f) && look.grainPower == 1.0f && !look.grainColored &&
              look.lut == nullptr && look.shadowTint == glm::vec3(0.0f) && look.midtoneTint == glm::vec3(0.0f) &&
              look.highlightTint == glm::vec3(0.0f),
          "… no exposure, grade, LUT, enhancement or halation; the bloom's knee and the grain's character as they always were",
          numbers(look.exposure, look.bloomKnee, look.grainPower));
    PostSettings wild;
    wild.distortion = -7.0f;
    wild.vignetteStrength = 3.0f;
    wild.lensFlare = -1.0f;
    wild.bloomStrength = 99.0f;
    wild.bloomRadius = 0.0f;
    wild.filmGrain = std::nanf("");
    wild.grainSize = 50.0f;
    wild.exposure = 40.0f;
    wild.hue = -720.0f;
    wild.saturation = -1.0f;
    wild.sharpenRadius = 0.0f;
    wild.shadowTint = glm::vec3(3.0f, -1.0f, 0.5f);
    wild.bloomTint = glm::vec3(std::nanf(""), 0.5f, 0.5f);
    const PostSettings kept = pose::clampedPostSettings(wild);
    check(kept.distortion == -1.0f && kept.vignetteStrength == 1.0f && kept.lensFlare == 0.0f && kept.bloomStrength == 2.0f &&
              kept.bloomRadius == 0.25f && kept.filmGrain == 0.0f && kept.grainSize == 4.0f,
          "numbers out of range are brought in, and one that is no number is the default");
    check(kept.exposure == 5.0f && kept.hue == -180.0f && kept.saturation == 0.0f && kept.sharpenRadius == 0.5f &&
              kept.shadowTint == glm::vec3(1.0f, 0.0f, 0.5f) && kept.bloomTint == glm::vec3(1.0f, 0.5f, 0.5f),
          "… the new ones too, and a color is brought into 0 to 1 (a channel that is no number is the default's)",
          numbers(kept.exposure, kept.hue, kept.sharpenRadius));
    // The camera's share and the scene's are put together.
    SceneCamera camera;
    camera.temperatureK = 3200.0f;
    PostSettings post;
    post.vignetteStrength = 0.5f;
    post.filmGrain = 0.4f;
    const CameraLook both = pose::cameraLookOf(&camera, post);
    const CameraLook alone = pose::cameraLookOf(nullptr, post);
    check(both.balanced() && both.vignette == 0.5f && both.grain == 0.4f && !alone.balanced() && alone.vignette == 0.5f &&
              alone.grainy(),
          "a look is the camera's white balance with the scene's post processing; a view of the viewport's own has the post processing alone");
}

void checkGrain() {
    checktool::section("film grain");
    const int w = 192;
    const int h = 108;
    // The noise itself: fixed on the pixels, between -1 and 1, no brighter than darker on average.
    double sum = 0.0;
    float  least = 1.0f;
    float  most = -1.0f;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float n = pose::grainAt(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, 1.0f);
            sum += static_cast<double>(n);
            least = std::min(least, n);
            most = std::max(most, n);
        }
    }
    const float mean = static_cast<float>(sum / static_cast<double>(w * h));
    check(least >= -1.0f && most <= 1.0f && least < -0.8f && most > 0.8f && std::abs(mean) < 0.02f,
          "the grain's noise runs from darker to brighter and is neither on average", numbers(least, most, mean));
    check(pose::grainAt(17.5f, 9.5f, 1.0f) == pose::grainAt(17.5f, 9.5f, 1.0f) &&
              pose::grainAt(17.5f, 9.5f, 1.0f) != pose::grainAt(18.5f, 9.5f, 1.0f),
          "it is fixed on the picture's pixels: the same place, the same grain");
    check(pose::grainCell(1.0f, 1080.0f) == 1.0f && pose::grainCell(1.0f, 2160.0f) == 2.0f && pose::grainCell(2.5f, 1080.0f) == 2.5f &&
              pose::grainCell(1.0f, 540.0f) == 1.0f,
          "a grain is as large in a taller picture, picture for picture, and never under a pixel");

    // On a picture: no grain changes nothing; grain roughens a flat picture, keeps its mean light
    // and leaves its coverage alone.
    CameraLook look;
    look.grain = 0.6f;
    look.grainSize = 1.0f;
    std::vector<float> picture = flat(w, h, 0.5f, 0.5f, 0.5f, 0.75f);
    pose::applyCameraLook(picture.data(), w, h, look);
    double total = 0.0;
    double spread = 0.0;
    double step1 = 0.0;
    bool   coverageKept = true;
    bool   grey = true;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float* p = at(picture, w, x, y);
            total += static_cast<double>(p[0]);
            spread += static_cast<double>((p[0] - 0.5f) * (p[0] - 0.5f));
            coverageKept = coverageKept && p[3] == 0.75f;
            grey = grey && p[0] == p[1] && p[1] == p[2];
            if (x + 1 < w) {
                step1 += static_cast<double>(std::abs(at(picture, w, x + 1, y)[0] - p[0]));
            }
        }
    }
    const float meanLight = static_cast<float>(total / static_cast<double>(w * h));
    const float deviation = static_cast<float>(std::sqrt(spread / static_cast<double>(w * h)));
    check(deviation > 0.03f && deviation < 0.12f && nearly(meanLight, 0.5f, 0.01f),
          "grain roughens a flat picture and keeps its light", numbers(meanLight, deviation));
    check(coverageKept && grey, "… without touching its coverage or its color");
    // A larger grain: neighbouring pixels are alike.
    look.grainSize = 4.0f;
    std::vector<float> coarse = flat(w, 1080, 0.5f, 0.5f, 0.5f, 1.0f); // (a 1080-high picture: the size is in its pixels)
    pose::applyCameraLook(coarse.data(), w, 1080, look);
    look.grainSize = 1.0f;
    std::vector<float> fine = flat(w, 1080, 0.5f, 0.5f, 0.5f, 1.0f);
    pose::applyCameraLook(fine.data(), w, 1080, look);
    double stepCoarse = 0.0;
    double stepFine = 0.0;
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x + 1 < w; ++x) {
            stepCoarse += static_cast<double>(std::abs(at(coarse, w, x + 1, y)[0] - at(coarse, w, x, y)[0]));
            stepFine += static_cast<double>(std::abs(at(fine, w, x + 1, y)[0] - at(fine, w, x, y)[0]));
        }
    }
    check(stepCoarse < stepFine * 0.5, "a larger Grain Size is a coarser grain: neighbouring pixels differ less",
          numbers(static_cast<float>(stepFine), static_cast<float>(stepCoarse)));
    (void)step1;

    // The grain of a supersampled picture goes on after it is averaged down: the two halves are the whole.
    CameraLook whole;
    whole.grain = 0.5f;
    whole.vignette = 0.6f;
    whole.whiteBalance = glm::vec3(1.1f, 1.0f, 0.8f);
    const CameraLook drawn = pose::lookWithoutGrain(whole);
    const CameraLook after = pose::lookGrainAlone(whole);
    check(drawn.grain == 0.0f && drawn.vignette == whole.vignette && drawn.whiteBalance == whole.whiteBalance && after.grain == whole.grain &&
              after.vignette == 0.0f && after.whiteBalance == glm::vec3(1.0f) && !after.warps(),
          "a supersampled picture is drawn without its grain, which goes on alone afterwards");
    std::vector<float> one = patterned(96, 64);
    std::vector<float> two = one;
    pose::applyCameraLook(one.data(), 96, 64, whole);
    pose::applyCameraLook(two.data(), 96, 64, drawn);
    pose::applyCameraLook(two.data(), 96, 64, after);
    float worst = 0.0f;
    for (std::size_t i = 0; i < one.size(); ++i) {
        worst = std::max(worst, std::abs(one[i] - two[i]));
    }
    check(worst < 1.0e-5f, "… and the two, one after the other, are the whole look", numbers(worst, 0.0f));
}

void checkBloom() {
    checktool::section("bloom");
    // The passes a radius is blurred in (util/bloompasses.h).
    float scales[pose::kBloomMostPasses];
    check(pose::bloomPassScales(1.0f, scales) == 1 && scales[0] == 1.0f && pose::bloomPassScales(0.5f, scales) == 1 && scales[0] == 0.5f,
          "a bloom of the usual width, or a narrower one, is one pair of blur passes");
    bool sums = true;
    for (const float radius : {1.5f, 2.0f, 3.0f, 4.0f, 8.0f, 16.0f}) {
        const int count = pose::bloomPassScales(radius, scales);
        float     total = 0.0f;
        for (int i = 0; i < count; ++i) {
            total += scales[i] * scales[i];
            // (No pass spreads its taps further than twice what the passes before it have smoothed.)
            sums = sums && (i == 0 || scales[i] <= 2.0f * std::sqrt(total - scales[i] * scales[i]) + 1.0e-4f);
        }
        sums = sums && count >= 2 && nearly(std::sqrt(total), radius, 1.0e-3f);
    }
    check(sums, "a wider one is several, whose widths add up (in squares) to the radius");
    check(pose::bloomHeightScale(1080.0f) == 1.0f && pose::bloomHeightScale(2160.0f) == 2.0f && pose::bloomHeightScale(600.0f) == 1.0f,
          "a bloom is as wide in a taller picture, picture for picture");

    // A dark picture with one small light far brighter than white.
    const int w = 320;
    const int h = 180;
    const auto scene = [&](float light) {
        std::vector<float> picture = flat(w, h, 0.05f, 0.05f, 0.05f, 1.0f);
        for (int y = h / 2 - 3; y < h / 2 + 3; ++y) {
            for (int x = w / 2 - 3; x < w / 2 + 3; ++x) {
                float* p = picture.data() + (static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4u;
                p[0] = light;
                p[1] = light * 0.5f;
                p[2] = light * 0.25f;
            }
        }
        return picture;
    };
    CameraLook look;
    look.bloom = 1.0f;
    const std::vector<float> plain = scene(12.0f);
    {
        std::vector<float>       picture = plain;
        const pose::PictureBloom bloom = pose::makePictureBloom(picture.data(), w, h, look);
        pose::applyCameraLook(picture.data(), w, h, look, true, &bloom);
        const float beside = at(picture, w, w / 2 + 6, h / 2)[0] - at(plain, w, w / 2 + 6, h / 2)[0];
        const float mid = at(picture, w, w / 2 + 11, h / 2)[0] - at(plain, w, w / 2 + 11, h / 2)[0];
        const float away = at(picture, w, w / 2 + 120, h / 2)[0] - at(plain, w, w / 2 + 120, h / 2)[0];
        check(!bloom.empty() && beside > 0.05f && mid > 0.0f && mid < beside && std::abs(away) < 1.0e-4f,
              "a light brighter than white glows into what is round it, less with the distance, and not far away",
              numbers(beside, mid, away));
        const float* glow = at(picture, w, w / 2 + 6, h / 2);
        const float* dark = at(plain, w, w / 2 + 6, h / 2);
        check(glow[0] - dark[0] > (glow[2] - dark[2]) * 2.0f, "… in the light's own color");
        check(at(picture, w, w / 2, h / 2)[0] >= at(plain, w, w / 2, h / 2)[0], "… and the light itself is no darker for it");
    }
    {
        // Nothing brighter than the threshold: no bloom. A lower threshold: the same picture glows.
        std::vector<float>       dim = scene(0.9f);
        const std::vector<float> before = dim;
        const pose::PictureBloom none = pose::makePictureBloom(dim.data(), w, h, look);
        pose::applyCameraLook(dim.data(), w, h, look, true, &none);
        float changed = 0.0f;
        for (std::size_t i = 0; i < dim.size(); ++i) {
            changed = std::max(changed, std::abs(dim[i] - before[i]));
        }
        CameraLook low = look;
        low.bloomThreshold = 0.2f;
        std::vector<float>       lit = before;
        const pose::PictureBloom some = pose::makePictureBloom(lit.data(), w, h, low);
        pose::applyCameraLook(lit.data(), w, h, low, true, &some);
        const float gained = at(lit, w, w / 2 + 8, h / 2)[0] - at(before, w, w / 2 + 8, h / 2)[0];
        check(changed < 1.0e-5f && gained > 0.005f, "the threshold: what is under it does not glow, and does once the threshold is under it",
              numbers(changed, gained));
    }
    {
        // The radius spreads it, the strength scales it, and a strength of nothing is no bloom.
        CameraLook wide = look;
        wide.bloomRadius = 3.0f;
        std::vector<float>       a = plain;
        std::vector<float>       b = plain;
        const pose::PictureBloom narrowBloom = pose::makePictureBloom(a.data(), w, h, look);
        const pose::PictureBloom wideBloom = pose::makePictureBloom(b.data(), w, h, wide);
        pose::applyCameraLook(a.data(), w, h, look, true, &narrowBloom);
        pose::applyCameraLook(b.data(), w, h, wide, true, &wideBloom);
        const float farNarrow = at(a, w, w / 2 + 40, h / 2)[0] - at(plain, w, w / 2 + 40, h / 2)[0];
        const float farWide = at(b, w, w / 2 + 40, h / 2)[0] - at(plain, w, w / 2 + 40, h / 2)[0];
        const float nearNarrow = at(a, w, w / 2 + 6, h / 2)[0] - at(plain, w, w / 2 + 6, h / 2)[0];
        const float nearWide = at(b, w, w / 2 + 6, h / 2)[0] - at(plain, w, w / 2 + 6, h / 2)[0];
        check(farWide > farNarrow * 3.0f && farWide > 0.002f && nearWide < nearNarrow,
              "a larger radius carries the glow further and thins it near the light", numbers(farNarrow, farWide, nearWide));
        CameraLook half = look;
        half.bloom = 0.5f;
        std::vector<float>       c = plain;
        const pose::PictureBloom halfBloom = pose::makePictureBloom(c.data(), w, h, half);
        pose::applyCameraLook(c.data(), w, h, half, true, &halfBloom);
        const float nearHalf = at(c, w, w / 2 + 6, h / 2)[0] - at(plain, w, w / 2 + 6, h / 2)[0];
        check(nearly(nearHalf, nearNarrow * 0.5f, nearNarrow * 0.02f), "half the strength is half the glow", numbers(nearNarrow, nearHalf));
        CameraLook off = look;
        off.bloom = 0.0f;
        std::vector<float> d = plain;
        check(pose::makePictureBloom(d.data(), w, h, off).empty() && !off.blooms(), "a strength of nothing makes no bloom");
    }
    {
        // A picture with coverage: the glow round a light in an empty picture counts as covered.
        std::vector<float> clear = scene(12.0f);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float* p = clear.data() + (static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4u;
                if (p[0] < 1.0f) {
                    p[0] = p[1] = p[2] = p[3] = 0.0f; // nothing there
                }
            }
        }
        std::vector<float>  kept = clear;
        pose::PictureBloom  bloom = pose::makePictureBloom(clear.data(), w, h, look);
        pose::applyCameraLook(kept.data(), w, h, look, true, &bloom);
        const float uncovered = at(kept, w, w / 2 + 10, h / 2)[3];
        bloom.asCoverage = true;
        pose::applyCameraLook(clear.data(), w, h, look, true, &bloom);
        const float covered = at(clear, w, w / 2 + 10, h / 2)[3];
        check(uncovered == 0.0f && covered > 0.05f && at(clear, w, 4, 4)[3] == 0.0f,
              "in a transparent picture the glow is coverage (where asked), and nothing far from the light is",
              numbers(uncovered, covered));
    }
    {
        // A picture twice as tall holds the same bloom, picture for picture.
        const int          w2 = 3840;
        const int          h2 = 2160;
        std::vector<float> large = flat(w2, h2, 0.05f, 0.05f, 0.05f, 1.0f);
        std::vector<float> small = flat(w2 / 2, h2 / 2, 0.05f, 0.05f, 0.05f, 1.0f);
        for (int y = -24; y < 24; ++y) {
            for (int x = -24; x < 24; ++x) {
                large[(static_cast<std::size_t>(h2 / 2 + y) * w2 + static_cast<std::size_t>(w2 / 2 + x)) * 4u] = 12.0f;
            }
        }
        for (int y = -12; y < 12; ++y) {
            for (int x = -12; x < 12; ++x) {
                small[(static_cast<std::size_t>(h2 / 4 + y) * (w2 / 2) + static_cast<std::size_t>(w2 / 4 + x)) * 4u] = 12.0f;
            }
        }
        const pose::PictureBloom bloomLarge = pose::makePictureBloom(large.data(), w2, h2, look);
        const pose::PictureBloom bloomSmall = pose::makePictureBloom(small.data(), w2 / 2, h2 / 2, look);
        const float atLarge = bloomLarge.at(glm::vec2(0.5f + 40.0f / static_cast<float>(w2), 0.5f)).r;
        const float atSmall = bloomSmall.at(glm::vec2(0.5f + 20.0f / static_cast<float>(w2 / 2), 0.5f)).r;
        check(bloomLarge.width == bloomSmall.width && bloomLarge.height == bloomSmall.height && atLarge > 0.01f &&
                  nearly(atLarge, atSmall, atSmall * 0.05f),
              "a 4K picture and the same picture at 1080 have the same bloom", numbers(atLarge, atSmall));
    }
}

const char* const kUsage =
    "usage: PoseStudioCameraLookCheck    the checks of a picture's look: the camera's white balance, the\n"
    "                                    post processing's lens effects, bloom and film grain\n"
    "                                    (CTest camera-look-check); it takes no arguments\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {}, kUsage); code >= 0) {
        return code;
    }
    checkNoLook();
    checkWhiteBalance();
    checkVignette();
    checkDistortion();
    checkFisheye();
    checkChromaticAndSoftness();
    checkFlare();
    checkMatteHalves();
    checkCamera();
    checkPostSettings();
    checkGrain();
    checkBloom();
    checkGradeAndFinish();
    return checktool::finish();
}
