// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file headlamp.h
 * @brief THE HEADLAMP AS THE SCENE IS LIT BY IT: what a camera's headlamp settings
 *        (scenecamera.h, HEADLAMP) come to for the scene as it stands, and the way it shines.
 *
 * A camera's headlamp lights the scene only while the viewport looks through that camera (and so
 * in a render made through it). The window reads the camera looked through, the lighting and the
 * light objects into ONE Headlamp (headlampOf) and hands it to the scene; the scene's camera block
 * carries it beside the light objects (cameraubo.h), and a render's capture hands it to the engine
 * as a sun (renderexport.h's renderHeadlamp).
 *
 * WHERE IT SHINES is the camera's own line of sight, read off the view it is drawn through
 * (headlampToward): a distant light, the same everywhere in the picture, so that walking the
 * camera back leaves the subject as brightly lit — what a headlamp is for. (A lamp AT the eye
 * would also cast no shadow the eye could see; a distant one along the line of sight casts a
 * thin one beside what stands off the picture's middle.)
 *
 * AUTOMATIC lights the scene while it has no light of its own: no light object switched on with
 * an intensity, and the key light (the Environment tab's) at 0 — the environment alone.
 *
 * Qt-free (std + GLM).
 */

#ifndef HEADLAMP_H
#define HEADLAMP_H

#include "lightingsettings.h"
#include "scenecamera.h"
#include "scenelight.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <vector>

namespace pose {

/// THE HEADLAMP'S SIZE in a render: a sun of this angular diameter (degrees) — a small lamp, its
/// shadows a little soft (the viewport's own headlamp casts none).
inline constexpr float kHeadlampAngleDeg = 2.0f;

/// What a camera's headlamp lights the scene with now. Unlit = no headlamp (its other members are
/// then nobody's business, and compare equal).
struct Headlamp {
    bool      lit = false;
    glm::vec3 color{1.0f, 1.0f, 1.0f}; ///< LINEAR rgb, the intensity NOT in it
    float     intensity = 1.0f;        ///< the irradiance it gives a surface facing it
    float     specular = 1.0f;         ///< 0..1: the share of its highlights a surface shows
    float     shadow = 1.0f;           ///< 0..1: how dark its shadows are in a render
    bool      cel = false;             ///< the cartoon renderer cuts its tones from it (not the key light)

    bool operator==(const Headlamp& o) const {
        if (lit != o.lit) {
            return false;
        }
        return !lit || (color == o.color && intensity == o.intensity && specular == o.specular && shadow == o.shadow &&
                        cel == o.cel);
    }
    bool operator!=(const Headlamp& o) const { return !(*this == o); }
};

/// Whether the scene has a light of its own besides the environment: a light object switched on
/// with an intensity, or the key light above 0 (what AUTOMATIC reads).
inline bool sceneHasOwnLight(const LightingSettings& lighting, const std::vector<SceneLight>& lights) {
    if (lighting.keyIntensity > 0.0f) {
        return true;
    }
    for (const SceneLight& light : lights) {
        if (lightShines(light, false)) { // (one hidden in the viewport lights nothing there)
            return true;
        }
    }
    return false;
}

/// What @p camera's headlamp lights the scene with (@p lighting, @p lights as they stand).
inline Headlamp headlampOf(const SceneCamera& camera, const LightingSettings& lighting, const std::vector<SceneLight>& lights) {
    Headlamp out;
    switch (camera.headlampMode) {
    case HeadlampMode::On: out.lit = true; break;
    case HeadlampMode::Off: out.lit = false; break;
    default: out.lit = !sceneHasOwnLight(lighting, lights); break;
    }
    if (!(camera.headlampIntensity > 0.0f) || !(glm::max(camera.headlampColor.x, glm::max(camera.headlampColor.y, camera.headlampColor.z)) > 0.0f)) {
        out.lit = false; // (a lamp at 0, or black, lights nothing: nothing for the scene to carry)
    }
    if (!out.lit) {
        return out;
    }
    out.color = gelAtTemperature(camera.headlampColor, camera.headlampTemperatureK); // (its gel at its temperature)
    out.intensity = std::max(camera.headlampIntensity, 0.0f);
    out.specular = std::clamp(camera.headlampSpecular, 0.0f, 1.0f);
    out.shadow = std::clamp(camera.headlampShadow, 0.0f, 1.0f);
    out.cel = camera.headlampCel;
    return out;
}

/// The unit direction TO the headlamp — back along the line of sight — of a camera whose view
/// matrix is @p view (the view's own +Z in the world).
inline glm::vec3 headlampToward(const glm::mat4& view) {
    const glm::vec3 back(view[0][2], view[1][2], view[2][2]);
    const float     length = glm::length(back);
    return length > 1.0e-6f ? back / length : glm::vec3(0.0f, 0.0f, 1.0f);
}

} // namespace pose

#endif // HEADLAMP_H
