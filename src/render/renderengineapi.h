// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderengineapi.h
 * @brief THE RENDER ENGINE INTERFACE: the binary contract between PoseStudio and a production
 *        render engine (Cycles — engines/cycles/) loaded at runtime as a shared library.
 *
 * A render engine is a PLUGIN: `PoseStudio.exe` builds and runs without one (a fresh clone still
 * needs only Qt + the Vulkan SDK), and an engine's own dependencies — Cycles brings OpenImageIO,
 * TBB, Embree, OpenImageDenoise and its GPU kernels — never reach the application's build. The
 * application describes the scene to render as PLAIN DATA (this file), the engine library turns
 * it into its own scene and renders it on its own threads, and the application polls for
 * progress and pixels.
 *
 * THE RULES OF THE BOUNDARY (an engine may be built with another configuration than the
 * application — a Release engine under a Debug application — so nothing with a layout that
 * depends on the build may cross):
 *   - only the types in this file cross: PODs, raw pointers with counts, UTF-8 `const char*`;
 *     no std:: types, no exceptions (an engine catches its own and reports through Status);
 *   - EVERY POINTER IN A Scene IS BORROWED and must stay valid until the render it was started
 *     with has ended — Engine::start() returned false, or cancel() / destroy() returned, or
 *     status() reported a final state — an engine may read pixels lazily from its render
 *     threads (a figure's 4K maps are not copied a third time);
 *   - memory is freed by the side that allocated it (an engine is destroyed with destroy(),
 *     never `delete`).
 *
 * CONVENTIONS (the application's own, so a snapshot is a copy and not a conversion):
 *   - world space is right-handed, +Y up, metres; a figure faces +Z;
 *   - mesh data is in WORLD space, posed as the viewport shows it;
 *   - colors are LINEAR Rec.709 unless said; an Image says its own encoding;
 *   - an image's row 0 is its TOP row and UV (0,0) is its top-left texel (v runs DOWN);
 *   - angles are radians.
 *
 * Bump POSESTUDIO_RENDER_API_VERSION on ANY change of this file's layout: the application
 * refuses an engine built against another version.
 */

#ifndef RENDERENGINEAPI_H
#define RENDERENGINEAPI_H

#include <cmath>
#include <cstdint>

#define POSESTUDIO_RENDER_API_VERSION 5

/// The one symbol an engine library exports (resolved by name): see CreateEngineFn below.
#define POSESTUDIO_RENDER_ENGINE_ENTRY "posestudio_create_render_engine"

namespace pose {
namespace renderapi {

// ---------------------------------------------------------------------------------------------
// Images
// ---------------------------------------------------------------------------------------------

enum class PixelFormat : int32_t {
    UInt8 = 0,   ///< 8 bits per channel
    Float32 = 1, ///< 32-bit float per channel
};

enum class ColorSpace : int32_t {
    SRgb = 0,   ///< display-encoded color (a base color, emission or sheen color map)
    Linear = 1, ///< linear color, or non-color data (roughness, a normal map, a mask)
};

/// One image in memory. `id` is its identity: two Image entries with the same id are the same
/// pixels (an engine loads them once).
struct Image {
    uint64_t    id = 0;
    const void* pixels = nullptr; ///< width × height × channels, tightly packed, row 0 = top
    int32_t     width = 0;
    int32_t     height = 0;
    int32_t     channels = 0; ///< 1, 3 or 4
    PixelFormat format = PixelFormat::UInt8;
    ColorSpace  colorSpace = ColorSpace::SRgb;
    const char* name = nullptr; ///< for logs
};

/// A material input's map: an image of the scene and, for a scalar input, the channel its
/// value rides in.
struct Texture {
    int32_t image = -1;   ///< index into Scene::images; -1 = no map
    /// 0..3 = that channel as a scalar; -1 = the image's color (an input that takes ONE value
    /// and is given the color reads its luminance: MapSlot::Subsurface is handed over so).
    int32_t channel = -1;
};

// ---------------------------------------------------------------------------------------------
// Materials (the canonical material, scene/materialparams.h, as a renderer reads it: the layer
// switches already applied — a layer that is off arrives with a weight of 0)
// ---------------------------------------------------------------------------------------------

enum class MapSlot : int32_t {
    BaseColor = 0,
    Opacity,           ///< the cutout: a mask's channel, or the base color image's alpha
    Roughness,
    Metallic,
    Specular,          ///< multiplies the specular weight
    Normal,            ///< tangent-space normal map
    Bump,              ///< height map
    Emission,
    Subsurface,        ///< the translucency color map: its luminance scales the subsurface weight
    DetailNormal,      ///< the tiled micro-detail normal map (handed over; no engine renders the Detail layer yet)
    CoatWeight,
    CoatRoughness,
    SheenWeight,
    SheenColor,
    ThinFilmThickness,
    TransmissionWeight,
    Count
};
constexpr int kMapSlotCount = static_cast<int>(MapSlot::Count);

enum MaterialFlags : uint32_t {
    kMaterialThinWalled = 1u << 0, ///< a sheet, not a solid (a pane, a leaf, a lash card)
    // (Bit 1 is free: nothing has ever set or read it. The shadow-catching floor is
    // Scene::floorShadows, not a material.)
    /// The normal map is DirectX-style (green = down the image). Unflagged, a normal map is
    /// OpenGL-style (green = up), which is what the engine is to read it as.
    kMaterialFlipNormalY = 1u << 2,
};

struct Material {
    const char* name = nullptr;
    uint32_t    flags = 0;

    // Base
    float baseColor[3] = {0.8f, 0.8f, 0.8f};
    float metallic = 0.0f;
    float diffuseRoughness = 0.0f;
    // Specular
    float specular = 1.0f; ///< 1 = the dielectric's own reflectance at `ior`
    float specularColor[3] = {1.0f, 1.0f, 1.0f};
    float roughness = 0.5f;
    float ior = 1.5f;
    float anisotropy = 0.0f;
    float anisotropyRotation = 0.0f;
    // Transmission
    float transmission = 0.0f;
    float transmissionColor[3] = {1.0f, 1.0f, 1.0f};
    /// The depth the tint is reached at, metres. 0 = the tint is the surface's; given a depth it
    /// is the volume's (a solid absorbs toward it; a thin wall, having no depth, is clear).
    float transmissionDepth = 0.0f;
    /// How rough the surface is to what passes through it; negative = `roughness`.
    float transmissionRoughness = -1.0f;
    // Subsurface
    float subsurface = 0.0f;                           ///< weight
    /// How far light diffuses under the surface before it comes back out, per channel, metres.
    float subsurfaceRadius[3] = {0.005f, 0.001f, 0.0005f};
    float subsurfaceAnisotropy = 0.0f;
    // Sheen
    float sheen = 0.0f;
    float sheenColor[3] = {1.0f, 1.0f, 1.0f};
    float sheenRoughness = 0.5f;
    // Coat
    float coat = 0.0f;
    float coatRoughness = 0.03f;
    float coatIor = 1.5f;
    float coatColor[3] = {1.0f, 1.0f, 1.0f};
    // Thin film
    float thinFilmThickness = 0.0f; ///< nanometres; 0 = no film
    float thinFilmIor = 1.33f;
    // Emission
    float emissionColor[3] = {0.0f, 0.0f, 0.0f};
    /// The emitted radiance is color × strength, in the scene's radiance units — the lights' own
    /// (see Light): a strength of 1 is the viewport's emission at 1.
    float emissionStrength = 0.0f;
    // Geometry
    float opacity = 1.0f;
    float normalStrength = 1.0f;
    /// The height map's strength: 1 = the viewport's bump at strength 1, and it may be NEGATIVE
    /// (the height inverted). How deep a relief that is in metres is the engine's to choose (the
    /// viewport's bump is a slope per texel: the Cycles bridge takes 0.2 mm, its kBumpDistance).
    float bumpStrength = 1.0f;
    // The Detail layer (the tiled micro-detail normal, MapSlot::DetailNormal): the application
    // fills these three, and no engine reads them yet — a render shows a zone without its detail.
    float detailWeight = 0.0f;
    float detailTiling[2] = {1.0f, 1.0f};
    float detailOffset[2] = {0.0f, 0.0f};
    // The material's UV transform: scale, then rotate about the UV origin, then translate — as
    // the viewport's vertex shader does it (shaders/mesh.vert; scene/uvtransform.h on the CPU):
    //     t = uv × uvTiling,   uv' = (c·t.x + s·t.y, −s·t.x + c·t.y) + uvOffset,
    // with c, s the cosine and sine of uvRotation.
    float uvTiling[2] = {1.0f, 1.0f};
    float uvOffset[2] = {0.0f, 0.0f};
    float uvRotation = 0.0f;

    Texture maps[kMapSlotCount];
};

// ---------------------------------------------------------------------------------------------
// Geometry
// ---------------------------------------------------------------------------------------------

/// One triangle mesh with one material — a model's material zone, posed, in world space.
struct Mesh {
    const char*     name = nullptr;
    const float*    positions = nullptr; ///< xyz per vertex
    const float*    normals = nullptr;   ///< xyz per vertex, unit (the smooth shading normals)
    const float*    uvs = nullptr;       ///< uv per vertex (v down), or null
    const float*    tangents = nullptr;  ///< xyzw per vertex: the UV tangent + bitangent sign, or null
    uint32_t        vertexCount = 0;
    const uint32_t* indices = nullptr;   ///< three per triangle
    uint32_t        indexCount = 0;
    int32_t         material = -1;       ///< index into Scene::materials
};

// ---------------------------------------------------------------------------------------------
// Camera, lights, environment
// ---------------------------------------------------------------------------------------------

struct Camera {
    /// Camera -> world, column-major (m[12..14] the eye). The camera looks down its -Z with +Y up.
    float cameraToWorld[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float fovY = 0.8726646f;  ///< vertical field of view (perspective)
    float orthoHeight = 0.0f; ///< > 0: ORTHOGRAPHIC, the view volume's full height in metres
    float nearClip = 0.05f;
    float farClip = 1000.0f;

    // --- A REAL CAMERA'S LENS (version 3; all neutral at their defaults) ---
    /// > 0: the field of view of the picture's LARGER side (a lens on a sensor: the same
    /// whichever way the picture is turned) — the vertical one is then derived from the picture's
    /// own shape (cameraFovY below) and @ref fovY is not read. 0: @ref fovY as it is.
    float fovLargerSide = 0.0f;
    /// A shift lens: the picture moved sideways and up by these shares of its width and height
    /// (+ = sees further right / higher), its perspective unchanged. (An orthographic view's too.)
    float shiftX = 0.0f;
    float shiftY = 0.0f;
    /// DEPTH OF FIELD: the lens opening's radius in metres (0 = everything sharp), the distance
    /// to what is sharp, the aperture's blades (0 = round) and their rotation (radians), and the
    /// blur's height over its width (an anamorphic lens: 2). (An orthographic view's too.)
    float   apertureRadius = 0.0f;
    float   focusDistance = 2.6f;
    int32_t apertureBlades = 0;
    float   apertureRotation = 0.0f;
    float   apertureRatio = 1.0f;

    // --- AN ORTHOGRAPHIC CAMERA (version 4) ---
    /// > 0: ORTHOGRAPHIC, the view volume's extent along the picture's LARGER side, in metres (an
    /// orthographic scene camera: as wide as its lens sees at its focus distance, whichever way
    /// the picture is turned) — the height is then derived from the picture's own shape
    /// (cameraOrthoHeight below) and @ref orthoHeight is not read.
    float orthoLargerSide = 0.0f;
};

/// The full HEIGHT, in metres, of an orthographic @p camera's view volume in a picture of
/// @p width x @p height pixels — 0 for a perspective one.
inline float cameraOrthoHeight(const Camera& camera, int width, int height) {
    if (!(camera.orthoLargerSide > 0.0f)) {
        return camera.orthoHeight > 0.0f ? camera.orthoHeight : 0.0f;
    }
    const float aspect = static_cast<float>(width > 0 ? width : 1) / static_cast<float>(height > 0 ? height : 1);
    return aspect > 1.0f ? camera.orthoLargerSide / aspect : camera.orthoLargerSide;
}

/// The VERTICAL field of view @p camera has in a picture of @p width x @p height pixels: its own
/// fovY, or the one its larger-side field of view comes to in a picture of that shape.
inline float cameraFovY(const Camera& camera, int width, int height) {
    if (!(camera.fovLargerSide > 0.0f)) {
        return camera.fovY;
    }
    const float aspect = static_cast<float>(width > 0 ? width : 1) / static_cast<float>(height > 0 ? height : 1);
    const float t = std::tan(0.5f * camera.fovLargerSide);
    return 2.0f * std::atan(aspect > 1.0f ? t / aspect : t);
}

enum class LightType : int32_t {
    Sun = 0, ///< a distant light: the viewport's key light, and a light object of that kind
    Point,   ///< shines every way from a point (a bulb)
    Spot,    ///< a point light held to a cone
    Area,    ///< a rectangle that shines from one face (a softbox, a window)
};

/// One light. ITS STRENGTH is the irradiance it puts on a surface facing it, in the scene's
/// radiance units: a Sun's wherever the surface is; a Point's, a Spot's and an Area light's ONE
/// METRE from it (on its axis) — twice as far, a quarter — so the same number means the same
/// brightness on a subject a metre away whatever the kind, and an Area light's size changes how
/// soft its shadows are, not how bright the subject is.
struct Light {
    LightType type = LightType::Sun;
    float     position[3] = {0.0f, 0.0f, 0.0f};   ///< where it is, metres (not a Sun's)
    float     direction[3] = {0.0f, -1.0f, 0.0f}; ///< the way it SHINES, unit (not a Point's)
    float     color[3] = {1.0f, 1.0f, 1.0f};
    float     strength = 1.0f;
    float     radius = 0.0f;  ///< Point / Spot: the source's radius, metres (its shadows' softness)
    float     angle = 0.01f;  ///< Sun: its angular diameter (the shadows' softness). Spot: the cone's full angle.
    float     blend = 0.15f;  ///< Spot: the share of the cone its edge fades over (0 = a hard edge)
    float     sizeU = 1.0f;   ///< Area: its width, metres (across `direction`, level where it can be)
    float     sizeV = 1.0f;   ///< Area: its height, metres
    int32_t   castShadow = 1;
    /// 0..1: the share of its light that surfaces REFLECT (their highlights); the rest lights
    /// them diffusely alone. 1 = a light as any is (a camera's headlamp may be less).
    float     specular = 1.0f;
    /// 0..1, with castShadow: how dark its shadows are — the share of its light that is stopped
    /// by what stands in its way (the rest passes, as if nothing did). 1 = a light as any is.
    float     shadow = 1.0f;
};

/// The lighting environment and what the camera sees behind the scene. Of `image` and `file` an
/// engine uses the IMAGE when both are given (the application gives one or the other).
///
/// THE PANORAMA'S MAPPING (the image's and the file's alike — the application's own,
/// EnvironmentImage::sample): equirectangular, and the unit direction d = (x, y, z) is found at
///     u = atan2(x, −z) / 2π   (wrapped into 0..1: u = 0 looks down −Z, u grows toward +X),
///     v = acos(y) / π         (from the TOP: row 0 is the +Y pole).
/// THE ROTATION turns the LOOKUP about +Y: with c, s the cosine and sine of `rotation`, the
/// direction d is looked up along (c·x + s·z, y, −s·x + c·z) — the viewport's rotateY
/// (shaders/include/camera_ubo.glsl), so a render's lighting and backdrop stand where the
/// viewport's do.
struct Environment {
    int32_t     image = -1;      ///< an equirectangular Image of the scene (row 0 = the +Y pole) …
    const char* file = nullptr;  ///< … or a panorama file the engine reads (.hdr / .exr); neither = `color`
    float       color[3] = {0.5f, 0.5f, 0.5f};
    float       rotation = 0.0f; ///< about +Y, radians (its sense: above)
    /// The environment's radiance scale. (ONE scale: a path tracer cannot light diffuse and
    /// glossy bounces by different amounts and stay consistent — the viewport's Specular dial
    /// has no counterpart here.)
    float strength = 1.0f;
    float ambient = 0.0f; ///< a uniform radiance added to the lighting (the Ambient Fill dial)
    /// What camera rays see: 0 = the flat `backdropColor`, 1 = the environment × backdropStrength.
    int32_t backdrop = 0;
    float   backdropColor[3] = {0.0f, 0.0f, 0.0f};
    float   backdropStrength = 1.0f;
};

struct Scene {
    const Image*    images = nullptr;
    uint32_t        imageCount = 0;
    const Material* materials = nullptr;
    uint32_t        materialCount = 0;
    const Mesh*     meshes = nullptr;
    uint32_t        meshCount = 0;
    const Light*    lights = nullptr;
    uint32_t        lightCount = 0;
    Camera          camera;
    Environment     environment;
    /// A shadow-catching floor at y = floorHeight (the viewport's grid plane): invisible but for
    /// the shadows on it.
    int32_t floorShadows = 0;
    float   floorHeight = 0.0f;
};

// ---------------------------------------------------------------------------------------------
// The render
// ---------------------------------------------------------------------------------------------

enum class DeviceType : int32_t { Cpu = 0, Cuda, Optix, Hip, OneApi, Metal };

struct DeviceInfo {
    char       id[192] = {0};   ///< what Settings::device names
    char       name[256] = {0}; ///< for the user ("NVIDIA GeForce RTX 4090")
    DeviceType type = DeviceType::Cpu;
};

struct Settings {
    int32_t     width = 1280;
    int32_t     height = 720;
    int32_t     samples = 256;
    /// A DeviceInfo::id; null or "" = the CPU. Read DURING the call it is passed to only (an
    /// engine copies it): unlike a Scene's pointers it need not outlive start().
    const char* device = nullptr;
    int32_t     denoise = 1;
    int32_t     maxBounces = 12;
    float       exposure = 1.0f; ///< a multiplier on the image (the viewport's Exposure dial)
    int32_t     transparentBackground = 0; ///< the backdrop left out: alpha = coverage
    int32_t     threads = 0; ///< CPU threads; 0 = all
    /// A VIEWPORT render: progressive — coarse at first, refined for as long as nothing changes
    /// — and KEPT ALIVE when its samples are done, so that Engine::update can change what it
    /// renders without paying for the device and the scene again. Ended by cancel() alone.
    int32_t     interactive = 0;
    /// With transparentBackground: the floor's SHADOWS ARE KEPT, as coverage. The picture's alpha
    /// is then the scene's coverage laid over the shadow's darkness — black, as opaque as the
    /// floor is shadowed — so the picture laid OVER a backdrop of the caller's (rgb + (1 - a) ·
    /// backdrop, in linear values) darkens it where a shadow falls: the form a composite over a
    /// plate needs (the application's Gaussian splat layers: RenderSession). 0 = the floor leaves
    /// no trace and alpha is the scene's coverage alone.
    int32_t     shadowAlpha = 0;
};

/// What Engine::update replaces in an interactive render.
enum UpdateFlags : uint32_t {
    kUpdateCamera = 1u << 0, ///< Scene::camera and Settings::width / height (nothing else is read)
    /// Everything: the scene is rebuilt from the description, and the SETTINGS are read again —
    /// the samples, the denoising, the bounces, the size, the exposure; never the device, the
    /// threads or `interactive`, which are the render's for its life.
    kUpdateScene = 1u << 1,
    /// The LIGHTING alone: Scene::lights, ::environment (with the images it names), ::floorShadows
    /// / ::floorHeight and Settings::exposure — the geometry and the materials stay as the last
    /// kUpdateScene (or start()) left them. What a light being moved needs, many times a second.
    kUpdateLighting = 1u << 2,
};

enum class State : int32_t { Idle = 0, Starting, Rendering, Finished, Cancelled, Failed };

struct Status {
    State    state = State::Idle;
    float    progress = 0.0f; ///< 0..1
    int32_t  sample = 0;      ///< samples rendered so far
    int32_t  samples = 0;     ///< of
    double   seconds = 0.0;   ///< render time so far
    uint64_t imageVersion = 0; ///< bumped whenever copyImage() would return other pixels
    /// The size of the image copyImage() hands over now (an interactive render's follows its
    /// updates) — and 0 × 0 until the first pixels OF THAT SIZE exist: at the start, and again
    /// after an update changed the size. (The application waits on exactly that.)
    int32_t  imageWidth = 0;
    int32_t  imageHeight = 0;
    /// An interactive render: the number of the last description the engine has taken in
    /// (start()'s is 1, each update(kUpdateScene) and update(kUpdateLighting) the next). See
    /// Engine::update for what it says about the descriptions' memory.
    uint64_t sceneVersion = 0;
    /// An interactive render: how many update() calls (of any kind, counted from 1 after each
    /// start()) have been taken in AND shown — the image holds a picture made after the n-th
    /// call once this reaches n. (A caller that waits for it between camera updates lets every
    /// step of a navigation be seen.)
    uint64_t updatesShown = 0;
    char     text[256] = {0};  ///< what the engine is doing ("Loading images", "Sample 12/256")
    char     error[512] = {0}; ///< State::Failed: why
};

/// A render engine instance. ONE RENDER AT A TIME: start() begins it on the engine's own
/// threads and returns; poll status() and copyImage() from the calling thread. start() while a
/// render of this instance is running ENDS that render first, as cancel() would — status() and
/// copyImage() then speak of the new one — so whoever shares an instance must agree on whose
/// render it is running (the application: RenderSession). A second instance — the entry function
/// called again — renders beside the first: the viewport's interactive render and a final render
/// each have their own.
///
/// THREADS: the application calls every method of one instance from ONE thread (its GUI thread).
/// An engine guards its entry points against its OWN render threads only.
///
/// AN INTERACTIVE RENDER'S STATE stays Rendering when its samples are done (Status::sample ==
/// samples says that): it never reports Finished — it is waiting for the next update — and ends
/// by cancel() (Cancelled) or by failing.
class Engine {
public:
    /// The engine's name and version, for the interface ("Cycles", "5.3.0").
    virtual const char* name() const = 0;
    virtual const char* version() const = 0;

    /// The devices it can render on, the CPU first.
    virtual int32_t deviceCount() = 0;
    virtual bool    device(int32_t index, DeviceInfo& out) = 0;

    /// Begins rendering @p scene, ending a render this instance is still running first. False
    /// (with Status::error set) if it could not start. See the file comment for how long the
    /// scene's pointers must live.
    virtual bool start(const Scene& scene, const Settings& settings) = 0;
    /// Stops the render and waits until the engine no longer touches the scene's memory.
    virtual void cancel() = 0;
    virtual void status(Status& out) = 0;
    /// Copies the image as it stands — linear RGBA float, row 0 = top, the exposure applied,
    /// alpha = coverage — into @p rgba. @p width × @p height must be the image's size: the size
    /// the render was started with, and for an interactive render the size of its last camera
    /// update once that is shown (Status::imageWidth / imageHeight say which it is now). False
    /// before the first pixels exist or if the size is not the image's.
    virtual bool copyImage(float* rgba, int32_t width, int32_t height) = 0;

    /// AN INTERACTIVE RENDER (Settings::interactive) is changed while it runs. Returns at once:
    /// the engine takes the change in on its own thread and starts over from the first sample.
    ///   kUpdateCamera — @p scene's camera and @p settings' size; nothing is borrowed.
    ///   kUpdateScene  — the whole of @p scene (and the camera). ITS POINTERS ARE BORROWED like
    ///                   start()'s, and the PREVIOUS scene description's stay borrowed until
    ///                   Status::sceneVersion has reached the number this call returns (the
    ///                   engine lets go of the old scene as it takes the new one in); a
    ///                   description superseded before it was taken in is never read.
    ///   kUpdateLighting — @p scene's lights, environment and floor. Its pointers (the lights,
    ///                   the images) are borrowed the same way, and the previous LIGHTING
    ///                   description's — or the lighting half of the scene description before
    ///                   it — until the version this call returns is in. The scene description
    ///                   stays borrowed throughout: its geometry and materials are still rendered.
    /// Returns the version that will hold once the change is in (the current one for a camera
    /// update), or 0 when no interactive render is running.
    virtual uint64_t update(const Scene& scene, const Settings& settings, uint32_t what) = 0;
    /// Pauses / resumes an interactive render (its device is left to another render meanwhile).
    /// Callable at any time after start(): a pause asked for BEFORE the render is up — the device
    /// still being created, the first scene still being built — must hold once it is (the engine
    /// remembers it; start() begins unpaused). No effect on a final render.
    virtual void setPaused(int32_t paused) = 0;

    /// Ends any render and frees the engine.
    virtual void destroy() = 0;

protected:
    ~Engine() = default;
};

/// The exported entry (POSESTUDIO_RENDER_ENGINE_ENTRY, C linkage). @p apiVersion is the
/// application's POSESTUDIO_RENDER_API_VERSION — an engine built against another returns null.
/// @p resourceDir is the folder the engine's own files (kernels, shaders) were installed to,
/// @p userDir a writable folder for its caches. Null on failure.
using CreateEngineFn = Engine* (*)(int32_t apiVersion, const char* resourceDir, const char* userDir);

} // namespace renderapi
} // namespace pose

#endif // RENDERENGINEAPI_H
