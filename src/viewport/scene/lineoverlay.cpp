// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file lineoverlay.cpp
 * @brief The line overlay's pipeline, buffers, and per-frame emission. See lineoverlay.h.
 */

#include "lineoverlay.h"

#include "camera.h"
#include "model.h"
#include "scenelight.h"
#include "vulkancommon.h" // kMaxFramesInFlight
#include "vulkanpipeline.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace pose {

namespace {

// The overlay's vertex budget, per frame slot: everything record() emits — the floor line (2), the
// skeleton (2 a bone), a pin or pointer marker (24 each), a pointer ray (2), a light's marker (up
// to 120, and 24 more for the selected one's handle). Far above any real scene's need (a
// 300-bone skeleton with a dozen pins and a few lights is about a thousand); what does not fit
// is left out, shape by shape — see LineWriter and kSelectedLightReserve.
constexpr uint32_t kMaxOverlayVerts = 8192;

// Room kept free for the SELECTED light's marker until it has been emitted: the largest marker
// (a point light's three rings, 120) with its handle (24). The lights come last in the buffer,
// so in a scene that fills it — some fifty point lights beside a pinned, skeleton-shown figure —
// the markers that drop out are the last lights', and without this the one just added and
// selected was the first to go: the light the user is working on had no marker.
constexpr uint32_t kSelectedLightReserve = 144;

// The floor grid's line color (linear) — shaders/grid.frag's kLineColor, which draws every grid
// line, major lines included (their boost is of COVERAGE, not of color). Change the two together.
constexpr float kGridLineGrey = 0.16f;

const glm::vec3 kUserPinColor(1.0f, 0.55f, 0.12f);    // a user pin's orange — and the selected light's
const glm::vec3 kContactPinColor(0.25f, 0.9f, 0.95f); // a drag's ground-contact pins
const glm::vec3 kJoinedPinColor(0.80f, 0.45f, 1.0f);  // joints pinned to each other: the tie and its two ends
const glm::vec3 kJoinedPinLitColor(1.0f, 0.86f, 1.0f); // ... and the end under the cursor or being moved

// Screen-roughly-constant overlay marker radius, so a joint or light marker keeps a consistent
// on-screen size as you dolly in/out: a small fraction of its distance to the camera in a
// perspective view — and of the CAMERA's own distance in an orthographic one, where nothing
// shrinks with its depth (the picture's scale is the orbit distance's: Camera::rebuildProjection).
// Sized by its own depth there, a marker a metre nearer than the target was drawn 40 % smaller
// than one at the target, and one behind it larger.
struct MarkerScale {
    glm::vec3 cameraPos{0.0f};
    bool      orthographic = false;
    float     distance = 0.0f; // the orbit distance (an orthographic view's scale)

    float radius(const glm::vec3& center) const {
        return 0.048f * (orthographic ? distance : glm::length(center - cameraPos));
    }
};

/// Writes line vertices into one frame slot's mapped buffer, never past its capacity: a shape
/// that does not fit is left out WHOLE (a line its two vertices, a marker its twenty-four), so a
/// full buffer truncates between shapes, never inside one.
struct LineWriter {
    LineVertex* verts = nullptr;
    uint32_t    count = 0;
    uint32_t    capacity = 0;

    bool fits(uint32_t vertices) const { return count + vertices <= capacity; }

    void line(const glm::vec3& a, const glm::vec3& b, const glm::vec3& col) {
        if (fits(2)) {
            verts[count++] = {a, col};
            verts[count++] = {b, col};
        }
    }

    /// A circle of radius @p r about @p c in the plane of @p u and @p w, as @p segments lines.
    void ring(const glm::vec3& c, const glm::vec3& u, const glm::vec3& w, float r, const glm::vec3& col,
              int segments = 20) {
        glm::vec3 previous = c + u * r;
        for (int i = 1; i <= segments; ++i) {
            const float     a = 6.2831853f * static_cast<float>(i) / static_cast<float>(segments);
            const glm::vec3 next = c + (u * std::cos(a) + w * std::sin(a)) * r;
            line(previous, next, col);
            previous = next;
        }
    }

    /// A pin marker: a small wireframe octahedron of radius @p r about @p c. 12 edges = 24 line
    /// vertices, all or none.
    void octahedron(const glm::vec3& c, float r, const glm::vec3& col) {
        if (!fits(24)) {
            return;
        }
        const glm::vec3 ax[3] = {glm::vec3(r, 0.0f, 0.0f), glm::vec3(0.0f, r, 0.0f),
                                 glm::vec3(0.0f, 0.0f, r)};
        for (int i = 0; i < 3; ++i) {
            const int j = (i + 1) % 3;
            for (int si = -1; si <= 1; si += 2) {
                const glm::vec3 a = c + ax[i] * static_cast<float>(si);
                for (int sj = -1; sj <= 1; sj += 2) {
                    verts[count++] = {a, col};
                    verts[count++] = {c + ax[j] * static_cast<float>(sj), col};
                }
            }
        }
    }
};

/// Orthographic side views (the Front/Back/Left/Right hotkeys) see the floor plane exactly
/// edge-on, where the grid shader's ray/plane intersection has nothing to hit — so the floor is
/// drawn as the one line it is from there: the y = 0 trace of the view plane through the target,
/// along the camera's right vector, in the grid's own line color (kGridLineGrey: the floor is
/// no brighter seen from the side than from anywhere else). Pure elevation drawings get their
/// ground line, as in any DCC's fixed side camera.
void emitFloorLine(LineWriter& out, const Camera& camera) {
    if (!camera.floorEdgeOn() || !out.fits(2)) {
        return;
    }
    // The floor's line runs LEVEL, along the view's right — which is the picture's right only
    // while the view is not rolled (an axis view turned on its own axis keeps its floor line on
    // the floor).
    const glm::mat4 view = camera.view();
    const glm::vec3 right = camera.rollAngle() == 0.0f ? glm::vec3(view[0][0], view[1][0], view[2][0]) // world-space screen right
                                                       : camera.levelRight();
    const glm::vec3 base(camera.target().x, 0.0f, camera.target().z);
    constexpr float kFloorLineHalfLength = 200.0f;
    const glm::vec3 floorLineGrey(kGridLineGrey);
    out.line(base - right * kFloorLineHalfLength, base + right * kFloorLineHalfLength, floorLineGrey);
}

/// The posing overlay of the active figure: (only when shown) the skeleton as line segments,
/// joint -> parent, the selected joint's highlighted; and a small cyan marker on each
/// ground-contact pin while an IK drag is live, so it is visible which feet the solve holds
/// planted. The skeleton is hidden by default — joints are grabbed directly on the figure — and
/// stays pickable regardless: picking (Scene::selectBoneAt) is independent of what is drawn here.
void emitSkeleton(LineWriter& out, const Model& fig, bool showSkeleton, const MarkerScale& scale) {
    if (fig.boneCount() == 0 || fig.hiddenInViewport()) { // (hidden in the Scene panel: no overlay of hers)
        return;
    }
    const int selected = fig.highlightBone();
    if (showSkeleton) {
        const glm::vec3 boneColor(0.25f, 0.85f, 1.0f); // cyan
        const glm::vec3 selColor(1.0f, 0.8f, 0.1f);    // yellow highlight
        for (std::size_t i = 0; i < fig.boneCount() && out.fits(2); ++i) {
            const int parent = fig.boneParent(i);
            if (parent < 0) {
                continue;
            }
            const bool hot = (static_cast<int>(i) == selected || parent == selected);
            const glm::vec3 c = hot ? selColor : boneColor;
            out.line(fig.boneWorldPosition(static_cast<std::size_t>(parent)), fig.boneWorldPosition(i), c);
        }
    }
    for (const int node : fig.activeContactPins()) {
        if (node >= 0 && static_cast<std::size_t>(node) < fig.boneCount()) {
            const glm::vec3 c = fig.boneWorldPosition(static_cast<std::size_t>(node));
            out.octahedron(c, 0.3f * scale.radius(c), kContactPinColor);
        }
    }
}

/// An orange marker on every USER-pinned joint of every figure, always shown — a pin persists
/// across drags, and the user must see where it is.
void emitUserPins(LineWriter& out, const std::vector<std::unique_ptr<Model>>& models, const MarkerScale& scale,
                  const PinPointRef& mark) {
    for (std::size_t m = 0; m < models.size(); ++m) {
        const std::unique_ptr<Model>& anyFig = models[m];
        if (!anyFig->isFigure() || anyFig->hiddenInViewport()) {
            continue;
        }
        for (std::size_t i = 0; i < anyFig->boneCount(); ++i) {
            if (anyFig->isBonePinned(i)) {
                const glm::vec3 c = anyFig->boneWorldPosition(i);
                out.octahedron(c, 0.45f * scale.radius(c), kUserPinColor);
            }
        }
        // JOINED PINS: a violet tie between the two PIN POINTS — at the pin's joints until a point
        // is moved (Armature::setJoinedPinPoint) — with a marker at each end, smaller than a user
        // pin's so a joint that is pinned both ways shows both. The marker under the cursor, or
        // being dragged, is drawn larger and lighter: it is a handle, and says so.
        for (std::size_t p = 0; p < anyFig->joinedPins().size(); ++p) {
            if (!out.fits(2)) {
                break;
            }
            const glm::vec3 ends[2] = {anyFig->joinedPinPointWorld(p, 0), anyFig->joinedPinPointWorld(p, 1)};
            out.line(ends[0], ends[1], kJoinedPinColor);
            for (int end = 0; end < 2; ++end) {
                const bool lit = mark == PinPointRef{static_cast<int>(m), static_cast<int>(p), end};
                out.octahedron(ends[end], (lit ? 0.5f : 0.3f) * scale.radius(ends[end]), lit ? kJoinedPinLitColor : kJoinedPinColor);
            }
        }
    }
}

/// The VR controllers' pointer rays (LineOverlay::setPointerLines): a segment each, and a marker
/// where the ray ends on something (a joint, a model, the floor).
void emitPointers(LineWriter& out, const std::vector<PointerLine>& pointers, const MarkerScale& scale) {
    for (const PointerLine& pointer : pointers) {
        if (!out.fits(2)) {
            break;
        }
        out.line(pointer.from, pointer.to, pointer.color);
        if (pointer.marker) {
            out.octahedron(pointer.to, 0.25f * scale.radius(pointer.to), pointer.color);
        }
    }
}

/// A NULL'S MARKER (Model::isNull): its three axes through its origin, as its transform has
/// them — so its turn and its scale show — with a small diamond where they cross; violet, the
/// selected one's in the pin orange. Its size is the null's own (Model::kNullHalfSize, scaled
/// with it), not the screen's: it is a place in the scene, and the box a click finds it by is
/// that size too.
void emitNullMarker(LineWriter& out, const Model& model, bool selected) {
    if (!out.fits(30)) {
        return;
    }
    const glm::vec3  col = selected ? kUserPinColor : glm::vec3(0.47f, 0.38f, 0.75f);
    const glm::mat4& transform = model.transform();
    const glm::vec3  c = glm::vec3(transform[3]);
    float            reach = 0.0f;
    for (int axis = 0; axis < 3; ++axis) {
        const glm::vec3 arm = glm::vec3(transform[axis]) * Model::kNullHalfSize;
        out.line(c - arm, c + arm, col);
        reach = std::max(reach, glm::length(arm));
    }
    out.octahedron(c, 0.25f * reach, col);
}

/// ONE LIGHT OBJECT'S MARKER (scenelight.h): the light where it stands, drawn as what it is — a
/// point light a small sphere of three rings; a spot the cone it lights; an area light its
/// rectangle with the face it shines from; a sun a disc with its rays — in a light's own warm
/// yellow, the selected one's in the pin orange, a switched-off one's grey. The marker's body
/// keeps a screen-constant size (it is a handle); a cone's opening and a rectangle's size are the
/// light's real numbers, in metres.
void emitLightMarker(LineWriter& out, const SceneLight& light, bool selected, const MarkerScale& scale) {
    const glm::vec3   col = selected ? kUserPinColor : (light.enabled ? glm::vec3(1.0f, 0.86f, 0.35f) : glm::vec3(0.45f));
    const glm::vec3   c = light.position;
    const float       r = 0.3f * scale.radius(c);
    const glm::vec3   shines = lightDirection(light);
    const LightFrame  frame = lightFrame(shines);
    switch (light.kind) {
    case LightKind::Point: {
        out.ring(c, glm::vec3(1, 0, 0), glm::vec3(0, 1, 0), r, col);
        out.ring(c, glm::vec3(0, 1, 0), glm::vec3(0, 0, 1), r, col);
        out.ring(c, glm::vec3(1, 0, 0), glm::vec3(0, 0, 1), r, col);
        break;
    }
    case LightKind::Spot: {
        // The cone: its rim a marker's reach down the beam (three for the selected light, so
        // where it points reads from across the scene), four spokes from the light.
        const float half = glm::radians(std::clamp(light.coneDeg, 1.0f, 179.0f)) * 0.5f;
        const float reach = (selected ? 6.0f : 2.5f) * r;
        const float rim = std::min(reach * std::tan(std::min(half, 1.4f)), reach * 3.0f);
        const glm::vec3 base = c + shines * reach;
        out.ring(base, frame.across, frame.up, rim, col, 28);
        for (int k = 0; k < 4; ++k) {
            const float a = 1.5707963f * static_cast<float>(k);
            out.line(c, base + (frame.across * std::cos(a) + frame.up * std::sin(a)) * rim, col);
        }
        out.ring(c, frame.across, frame.up, 0.35f * r, col, 12);
        break;
    }
    case LightKind::Area: {
        const glm::vec3 hu = frame.across * (0.5f * std::max(light.width, 0.01f));
        const glm::vec3 hv = frame.up * (0.5f * std::max(light.height, 0.01f));
        out.line(c - hu - hv, c + hu - hv, col);
        out.line(c + hu - hv, c + hu + hv, col);
        out.line(c + hu + hv, c - hu + hv, col);
        out.line(c - hu + hv, c - hu - hv, col);
        out.line(c - hu - hv, c + hu + hv, col * 0.6f); // (the face: its diagonals, dimmer)
        out.line(c + hu - hv, c - hu + hv, col * 0.6f);
        out.line(c, c + shines * ((selected ? 5.0f : 2.0f) * r), col); // the side it shines from
        break;
    }
    default: { // a sun: a disc and its parallel rays
        out.ring(c, frame.across, frame.up, r, col);
        const float length = (selected ? 6.0f : 3.0f) * r;
        out.line(c, c + shines * length, col);
        for (int k = 0; k < 4; ++k) {
            const float     a = 0.7853982f + 1.5707963f * static_cast<float>(k);
            const glm::vec3 from = c + (frame.across * std::cos(a) + frame.up * std::sin(a)) * r;
            out.line(from, from + shines * (0.6f * length), col);
        }
        break;
    }
    }
    if (selected) {
        // The selected light's handle, so the light under the cursor is the one that reads.
        out.octahedron(c, 0.5f * r, col);
    }
}

/// A camera's HEADLAMP, as a light bulb standing over the camera (CameraMarker::headlamp): a glass
/// of two crossed rings — a ball from any side — on a screw base of two short bars; lit, five rays
/// round its top. Upright in the camera's own frame, over the camera's eye; @p r is the marker's
/// reach (the pyramid is two to four of them deep), and the bulb some three of them tall, so that
/// it reads at a glance.
void emitHeadlampBulb(LineWriter& out, const CameraMarker& camera, float r) {
    if (camera.headlamp == 0) {
        return;
    }
    const bool      lit = camera.headlamp == 1;
    const glm::vec3 col = lit ? glm::vec3(1.0f, 0.86f, 0.35f) : glm::vec3(0.45f); // (the lights' yellow; switched off: grey)
    const float     glass = 1.1f * r;
    const glm::vec3 base = camera.position + camera.up * (1.4f * r) - camera.forward * (0.5f * r);
    const glm::vec3 centre = base + camera.up * (0.7f * r + glass);
    out.ring(centre, camera.right, camera.up, glass, col, 16);
    out.ring(centre, camera.forward, camera.up, glass, col, 16);
    // The neck down to the base, and the base's two bars.
    const float neck = 0.45f * glass;
    out.line(centre - camera.up * glass + camera.right * neck, base + camera.right * neck, col);
    out.line(centre - camera.up * glass - camera.right * neck, base - camera.right * neck, col);
    out.line(base - camera.right * neck, base + camera.right * neck, col);
    const glm::vec3 lower = base - camera.up * (0.35f * r);
    out.line(lower - camera.right * (0.7f * neck), lower + camera.right * (0.7f * neck), col);
    if (!lit) {
        return;
    }
    for (int k = 0; k < 5; ++k) {
        const float     a = 3.14159265f * (0.1f + 0.2f * static_cast<float>(k)); // 18 … 162 degrees over its top
        const glm::vec3 d = camera.right * std::cos(a) + camera.up * std::sin(a);
        out.line(centre + d * (glass * 1.35f), centre + d * (glass * 1.95f), col);
    }
}

/// A plane square to the selected camera's line of sight @p at metres out, as wide as its picture
/// is there: a rectangle, and with @p grid the lines that cross it in thirds (the focus plane).
void emitCameraPlane(LineWriter& out, const CameraMarker& camera, float at, const glm::vec3& col, bool grid) {
    const float     reach = camera.orthographic ? camera.focusDistance : at; // (an orthographic picture: one width)
    const glm::vec3 centre = camera.position + camera.forward * at;
    const glm::vec3 hu = camera.right * (reach * camera.tanHalfWidth);
    const glm::vec3 hv = camera.up * (reach * camera.tanHalfHeight);
    const glm::vec3 corners[4] = {centre - hu - hv, centre + hu - hv, centre + hu + hv, centre - hu + hv};
    for (int k = 0; k < 4; ++k) {
        out.line(corners[k], corners[(k + 1) % 4], col);
    }
    if (grid) {
        for (int k = 1; k <= 2; ++k) {
            const float s = -1.0f + 2.0f * static_cast<float>(k) / 3.0f;
            out.line(centre + hu * s - hv, centre + hu * s + hv, col * 0.7f);
            out.line(centre - hu + hv * s, centre + hu + hv * s, col * 0.7f);
        }
    }
}

/// The selected camera's DEPTH OF FIELD (CameraMarker): the four edges of its field of view from
/// the camera out to the far limit of what is sharp — on, dotted, to three times the focus
/// distance where that limit is infinity — the near and far limits as planes, and the focus plane
/// between them as a plane crossed in thirds.
void emitDepthOfField(LineWriter& out, const CameraMarker& camera, const glm::vec3& col) {
    const float focus = std::max(camera.focusDistance, 1.0e-3f);
    const float nearLimit = std::clamp(camera.dofNear, 0.0f, focus);
    const bool  endless = camera.dofFar <= 0.0f;
    const float farLimit = endless ? 3.0f * focus : std::max(camera.dofFar, focus);
    const glm::vec3 dim = col * 0.55f;
    const auto      corner = [&](float at, int k) {
        const float reach = camera.orthographic ? focus : at;
        const float sx = (k == 1 || k == 2) ? 1.0f : -1.0f;
        const float sy = k >= 2 ? 1.0f : -1.0f;
        return camera.position + camera.forward * at + camera.right * (sx * reach * camera.tanHalfWidth) +
               camera.up * (sy * reach * camera.tanHalfHeight);
    };
    for (int k = 0; k < 4; ++k) {
        const glm::vec3 from = camera.orthographic ? corner(0.0f, k) : camera.position;
        if (!endless) {
            out.line(from, corner(farLimit, k), dim);
            continue;
        }
        // To the focus solid; beyond it, dotted: the sharp zone runs on to infinity.
        out.line(from, corner(focus, k), dim);
        constexpr int kDots = 8;
        for (int d = 0; d < kDots; ++d) {
            const float a = focus + (farLimit - focus) * (static_cast<float>(2 * d) / (2.0f * kDots));
            const float b = focus + (farLimit - focus) * (static_cast<float>(2 * d + 1) / (2.0f * kDots));
            out.line(corner(a, k), corner(b, k), dim);
        }
    }
    if (nearLimit > 1.0e-3f) {
        emitCameraPlane(out, camera, nearLimit, dim, false);
    }
    if (!endless) {
        emitCameraPlane(out, camera, farLimit, dim, false);
    }
    emitCameraPlane(out, camera, focus, col, true);
}

/// ONE SCENE CAMERA'S MARKER (CameraMarker): the pyramid of what it sees, a marker's reach deep
/// (the selected one's twice that), the picture's top marked, its headlamp's bulb; and for the
/// selected camera its line of sight out to where it is focused — with a small cross there, or
/// with its depth of field on, the planes of its depth of field (emitDepthOfField).
void emitCameraMarker(LineWriter& out, const CameraMarker& camera, const MarkerScale& scale) {
    const glm::vec3 col = camera.selected ? kUserPinColor : glm::vec3(0.55f, 0.78f, 1.0f);
    const glm::vec3 c = camera.position;
    const float     r = 0.3f * scale.radius(c);
    // The picture's rectangle, a marker's reach ahead — never so wide that a wide lens fills the view.
    const float     widest = std::max(std::max(camera.tanHalfWidth, camera.tanHalfHeight), 1.0e-3f);
    const float     depth = (camera.selected ? 4.0f : 2.2f) * r / std::max(widest, 0.5f);
    const glm::vec3 centre = c + camera.forward * depth;
    const glm::vec3 hu = camera.right * (depth * camera.tanHalfWidth);
    const glm::vec3 hv = camera.up * (depth * camera.tanHalfHeight);
    const glm::vec3 corners[4] = {centre - hu - hv, centre + hu - hv, centre + hu + hv, centre - hu + hv};
    for (int k = 0; k < 4; ++k) {
        out.line(c, corners[k], col);
        out.line(corners[k], corners[(k + 1) % 4], col);
    }
    // The picture's top: a small roof on its upper edge.
    const glm::vec3 peak = centre + hv * 1.45f;
    out.line(centre - hu * 0.45f + hv, peak, col);
    out.line(peak, centre + hu * 0.45f + hv, col);
    emitHeadlampBulb(out, camera, r);
    if (camera.selected) {
        if (camera.depthOfField) {
            emitDepthOfField(out, camera, col);
        } else {
            const glm::vec3 focus = c + camera.forward * camera.focusDistance;
            const float     tick = 0.25f * scale.radius(focus);
            out.line(centre, focus, col * 0.6f);
            out.line(focus - camera.right * tick, focus + camera.right * tick, col);
            out.line(focus - camera.up * tick, focus + camera.up * tick, col);
        }
        out.octahedron(c, 0.5f * r, col);
    }
}

} // namespace

LineOverlay::LineOverlay(VulkanContext& context, VkRenderPass renderPass,
                         VkDescriptorSetLayout cameraSetLayout, const std::vector<char>& vertSpirv,
                         const std::vector<char>& fragSpirv) {
    // Skeleton overlay: a colored line list drawn over the figure (depth test OFF, so every joint
    // is visible through the body). Uses set 0 (camera) only; per-vertex color.
    PipelineConfig lineConfig;
    lineConfig.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    lineConfig.depthTestEnable = false;
    lineConfig.depthWriteEnable = false;
    lineConfig.blendEnable = false;
    lineConfig.colorWriteAlpha = false; // overlay lines must not touch the SSS mask
    lineConfig.colorAttachmentCount = 2; // the spec target is present but masked off
    lineConfig.pushConstantSize = 0;
    VkVertexInputBindingDescription lineBinding{};
    lineBinding.binding = 0;
    lineBinding.stride = sizeof(LineVertex);
    lineBinding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    std::array<VkVertexInputAttributeDescription, 2> lineAttrs{};
    lineAttrs[0].location = 0;
    lineAttrs[0].binding = 0;
    lineAttrs[0].format = VK_FORMAT_R32G32B32_SFLOAT;
    lineAttrs[0].offset = offsetof(LineVertex, pos);
    lineAttrs[1].location = 1;
    lineAttrs[1].binding = 0;
    lineAttrs[1].format = VK_FORMAT_R32G32B32_SFLOAT;
    lineAttrs[1].offset = offsetof(LineVertex, color);
    lineConfig.vertexBindings.assign(1, lineBinding);
    lineConfig.vertexAttributes.assign(lineAttrs.begin(), lineAttrs.end());
    lineConfig.descriptorSetLayouts = {cameraSetLayout}; // set 0 = camera UBO
    m_pipeline = std::make_unique<VulkanPipeline>(context, renderPass, vertSpirv, fragSpirv,
                                                  lineConfig);

    // One overlay vertex buffer per frame-in-flight (see the member comment in the header).
    m_vertexBuffers.reserve(kMaxFramesInFlight);
    for (int i = 0; i < kMaxFramesInFlight; ++i) {
        m_vertexBuffers.emplace_back(context, kMaxOverlayVerts * sizeof(LineVertex),
                                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VMA_MEMORY_USAGE_AUTO,
                                     VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                                         VMA_ALLOCATION_CREATE_MAPPED_BIT);
    }
}

LineOverlay::~LineOverlay() = default;

void LineOverlay::record(VkCommandBuffer cmd, const Camera& camera, VkDescriptorSet cameraSet,
                         const std::vector<std::unique_ptr<Model>>& models,
                         const Model* activeFigure, const Model* selectedModel,
                         const std::vector<SceneLight>& lights, int selectedLight,
                         const PinPointRef& pinPointMark, uint32_t frameIndex) {
    VulkanBuffer& lineBuffer = m_vertexBuffers[frameIndex];
    const MarkerScale scale{camera.position(), camera.projectionIsOrthographic(), camera.distance()};
    const bool        lightSelected = selectedLight >= 0 && static_cast<std::size_t>(selectedLight) < lights.size();

    // The emission order is the DRAW order (one line list, depth test off: what is emitted later
    // is drawn over what came before). Until the selected light's marker is in, the writer keeps
    // room for it (kSelectedLightReserve).
    LineWriter out;
    out.verts = static_cast<LineVertex*>(lineBuffer.mappedData());
    out.capacity = kMaxOverlayVerts - (lightSelected ? kSelectedLightReserve : 0u);

    emitFloorLine(out, camera);
    if (activeFigure != nullptr) {
        emitSkeleton(out, *activeFigure, m_showSkeleton, scale);
    }
    emitUserPins(out, models, scale, pinPointMark);
    emitPointers(out, m_pointerLines, scale);
    for (const std::unique_ptr<Model>& model : models) {
        if (model->isNull() && !model->hiddenInViewport()) { // (hidden in the Scene panel: no marker)
            emitNullMarker(out, *model, model.get() == selectedModel);
        }
    }
    for (const CameraMarker& marker : m_cameraMarkers) {
        emitCameraMarker(out, marker, scale);
    }
    for (std::size_t i = 0; i < lights.size(); ++i) {
        const bool selected = static_cast<int>(i) == selectedLight;
        if (lights[i].outline.hiddenViewport) {
            continue; // hidden in the Scene panel: no marker (and no light: lightShines)
        }
        if (selected) {
            out.capacity = kMaxOverlayVerts; // its reserved room, and whatever is left after it
        }
        emitLightMarker(out, lights[i], selected, scale);
    }
    const uint32_t count = out.count;

    if (count > 0) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->handle());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->layout(), 0, 1,
                                &cameraSet, 0, nullptr);
        const VkBuffer vb = lineBuffer.handle();
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &offset);
        vkCmdDraw(cmd, count, 1, 0, 0);
    }
}

} // namespace pose
