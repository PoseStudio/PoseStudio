// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
// camera_ubo.glsl — the per-frame camera/lighting uniform block (descriptor set 0, binding 0)
// and the environment-rotation helper that goes with its params2.z dial.
//
// ONE declaration for every stage that binds the block. It mirrors Scene's CameraUbo (cameraubo.h,
// 1184 bytes std140) member for member; a stage that needs only the view-projection still declares
// the whole block through this include — a partial-but-misordered subset (e.g. skipping `view`)
// would put later fields at the wrong std140 offsets, and a full declaration costs nothing.
//
// Included by: mesh.vert/frag, background.vert/frag, skeleton.vert, splat.vert. Needs
// GL_GOOGLE_include_directive.

// One LIGHT OBJECT of the scene (scenelight.h; cameraubo.h's LightUbo).
struct SceneLightUbo {
    vec4 position;  // xyz = where it is (world); w = its kind (0 point, 1 spot, 2 area, 3 sun)
    vec4 direction; // xyz = the way it shines (unit); w = the least squared distance it is evaluated at
    vec4 color;     // rgb = color × intensity (the irradiance a metre away); w = a spot's cos(half cone)
    vec4 params;    // x = a spot's edge: 1 / ((1 - cos half cone) × blend); y = the share of its
                    // highlights LEFT OUT (0 for a light object; 1 - a camera headlamp's specular share)
};
const int kSceneLights = 8;

layout(set = 0, binding = 0) uniform CameraUbo {
    mat4 viewProj;
    mat4 view;
    mat4 lightViewProj; // key light's ortho view-projection (shadow-map space)
    vec4 cameraPos;   // xyz = the eye (w = 1); in an ORTHOGRAPHIC view the unit direction TO the eye
                      // (w = 0): a view vector is normalize(cameraPos.xyz - worldPos * cameraPos.w)
    vec4 lightDir;    // key light (direction TO the light)
    vec4 lightColor;
    vec4 fillDir;     // fill light (softer, opposite the key)
    vec4 fillColor;
    vec4 rimDir;      // rim / back light (behind the subject, pops the silhouette)
    vec4 rimColor;
    vec4 ambient;
    vec4 params;  // x = shade mode, y = exposure, z = specularIntensity, w = ambientFill
    vec4 sh[9];   // environment diffuse irradiance: 9 SH coefficients (rgb in .xyz)
    vec4 params2; // x = diffuseIntensity, y = keyIntensity, z = envRotation(rad),
                  // w = the joint highlight color's luminance (what the tint divides by)
    vec4 params3; // x = subsurface, y = rimIntensity, z = backdrop mode (1 = environment,
                  // 2 = ground-projected dome), w = backdrop blur (prefiltered mips)
    vec4 params4; // x = backdrop brightness, y = dome radius (world units),
                  // z = shadow intensity (0..1), w = the wireframe overlay's linear grey
    vec4 selection; // the SELECTED-JOINT highlight (Preferences -> Selection): rgb = its color,
                    // LINEAR; a = its opacity at a full skin weight
    vec4 lightInfo; // x = how many of `lights` are in use
    SceneLightUbo lights[kSceneLights]; // the scene's light objects (the PBR mode shades with them)
    // THE CARTOON RENDERER (toonsettings.h; mesh.frag's mode 5):
    vec4 toonA; // x = the cartoon level (0..1), y = tone steps (1..5), z = shadow size, w = softness
    vec4 toonB; // rgb = the shadow tint (linear), a = shadow strength
    vec4 toonC; // x = cast shadows, y = highlights, z = rim, w = saturation
    vec4 toonD; // x = fill (1 = the colors, 0 = the paper), y = the shadow's pattern (0 solid,
                // 1 halftone, 2 hatching, 3 pencil), z = the pattern's cell in pixels, w = the depth the
                // line passes are given: 0 = a perspective view's (1 / distance, gl_FragCoord.w),
                // else an orthographic view's scale (1 / the camera's distance)
    vec4 toonE; // rgb = the paper (linear), a = the scene pass's sample count (a cut card's coverage)
    vec4 toonF; // rgb = the line color (linear: the ink a pattern or an unfilled shadow is drawn in),
                // a = the pattern's turn from 45 degrees, in radians
    vec4 hover; // THE HOVER HIGHLIGHT (Preferences -> Selection; selectionstyle.h): rgb = its color
                // over that color's own luminance, times its gain (so the tint is rgb x the
                // surface's luminance); a = its opacity at a full skin weight (0 = not drawn)
} cam;

// Rotates a direction about the vertical (Y) axis — used to spin the lighting environment (its SH
// diffuse and prefiltered specular, and the visible backdrop) around the subject without
// re-baking, from the panel's rotation dial (cam.params2.z).
vec3 rotateY(vec3 v, float angle) {
    float c = cos(angle), s = sin(angle);
    return vec3(c * v.x + s * v.z, v.y, -s * v.x + c * v.z);
}
