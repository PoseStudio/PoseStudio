// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file lineoverlay.h
 * @brief The viewport's line overlays: the posing skeleton, the joint-pin markers, the light
 *        objects' markers, and the orthographic side views' floor line — one host-mapped line
 *        buffer, one draw.
 *
 * Everything drawn as lines over the scene goes through here — one draw, recorded by the Scene
 * in the main pass AFTER THE FLOOR GRID (Scene::recordLineOverlay, which the renderer calls once
 * the grid is in, so a marker stands over the grid's lines and its contact shadow; in the
 * Rendered mode Scene::recordOverlays, over the path-traced picture) — so there is exactly one
 * overlay draw per frame whatever is showing. The skeleton is
 * hidden by default — joints are grabbed directly on the figure, so the character isn't
 * cluttered with a bone cage — and picking never depends on it (bonepicker.h hit-tests the joints
 * regardless). The pin markers, by contrast, always show: a user pin persists across drags and
 * the user must see where it is. The floor line exists because an orthographic side view sees
 * the floor plane exactly edge-on, where the grid shader's ray/plane intersection has nothing to
 * hit. The overlay runs even with no models in the scene — that is what keeps the floor line on
 * screen in an empty viewport. Qt-free (Vulkan + std + GLM).
 */

#ifndef LINEOVERLAY_H
#define LINEOVERLAY_H

#include "vulkanbuffer.h"

#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace pose {

class Camera;
class Model;
struct PinPointRef; // (armaturetypes.h)
struct SceneLight;
class VulkanContext;
class VulkanPipeline;

/// A vertex of the line overlay: a world-space point + its color. Must match skeleton.vert.
struct LineVertex {
    glm::vec3 pos;
    glm::vec3 color;
};

/// A pointer drawn by the overlay — a VR controller's ray (VR Mode, vulkanwindow_vr.cpp): the
/// segment @p from -> @p to in @p color, with a small marker at @p to when @p marker (the ray's
/// end on a joint, a model or the floor). Set per frame; empty outside VR Mode.
/// ONE SCENE CAMERA'S MARKER (scenecamera.h; the window hands them over, every camera but the
/// one the viewport looks through): where the camera stands and what it sees, as the open end of
/// its view — a pyramid from the camera through the corners of its picture, a tick on the
/// picture's top edge, and a LIGHT BULB over the camera while its headlamp is on (lit: yellow,
/// with rays; set to light but not lighting now — Automatic in a scene with a light of its own,
/// or no intensity: grey). The selected one (the Camera tab's) is drawn in the selection color
/// with its line of sight out to its focus distance — and, WITH DEPTH OF FIELD ON, what it sees
/// out to there and beyond: its field of view out to the far limit of what is sharp, the FOCUS
/// PLANE as a plane, and the near and far limits of the depth of field as planes too
/// (cameraDepthOfFieldLimits; a far limit at infinity: the field of view runs on, dotted).
struct CameraMarker {
    glm::vec3 position{0.0f};
    glm::vec3 forward{0.0f, 0.0f, -1.0f}; ///< The way it looks (unit).
    glm::vec3 right{1.0f, 0.0f, 0.0f};    ///< The picture's right and up (unit; the camera's roll is in them).
    glm::vec3 up{0.0f, 1.0f, 0.0f};
    float     tanHalfWidth = 0.36f;       ///< The tangents of the picture's half angles.
    float     tanHalfHeight = 0.24f;
    float     focusDistance = 0.0f;       ///< Metres along the line of sight.
    bool      selected = false;
    int       headlamp = 0;               ///< 0 off (no bulb), 1 lighting the scene through it, 2 on but not lighting
    bool      depthOfField = false;       ///< Its depth of field is on (the planes are drawn for the selected one).
    float     dofNear = 0.0f;             ///< The near and far limits of what is sharp, metres (far 0 = infinity).
    float     dofFar = 0.0f;
    bool      orthographic = false;       ///< Its picture is as wide at every distance as at the focus distance.
};

struct PointerLine {
    glm::vec3 from{0.0f};
    glm::vec3 to{0.0f};
    glm::vec3 color{1.0f};
    bool      marker = false;
};

class LineOverlay {
public:
    /// Builds the line pipeline (skeleton.vert/frag, LINE_LIST, depth test OFF so the lines are
    /// visible through the body, alpha and the specular attachment masked — overlay lines must
    /// not touch the SSS mask) against the main pass, with @p cameraSetLayout as its only set,
    /// plus one host-mapped vertex buffer per frame in flight.
    LineOverlay(VulkanContext& context, VkRenderPass renderPass,
                VkDescriptorSetLayout cameraSetLayout, const std::vector<char>& vertSpirv,
                const std::vector<char>& fragSpirv);
    ~LineOverlay();

    LineOverlay(const LineOverlay&) = delete;
    LineOverlay& operator=(const LineOverlay&) = delete;

    /// Show/hide the skeleton line list (View -> Show Skeleton / the strip's Skeleton button).
    void setShowSkeleton(bool on) { m_showSkeleton = on; }
    bool showSkeleton() const { return m_showSkeleton; }
    /// The pointer lines to draw from now on (VR Mode's controller rays; empty = none).
    void setPointerLines(std::vector<PointerLine> lines) { m_pointerLines = std::move(lines); }
    /// The scene cameras' markers to draw from now on (empty = none).
    void setCameraMarkers(std::vector<CameraMarker> markers) { m_cameraMarkers = std::move(markers); }

    /// Emits this frame's lines into frame slot @p frameIndex's buffer and draws them (nothing
    /// is recorded when there are none). @p cameraSet is this frame's set-0 descriptor;
    /// @p activeFigure the posing target whose skeleton and contact pins are drawn (null =
    /// none); user pins are drawn on EVERY figure in @p models, and every NULL among them gets
    /// its marker (@p selectedModel's in the selection color); every light of @p lights gets
    /// its marker (@p selectedLight's in the selection color, with what its numbers say — a
    /// spot's cone, an area light's rectangle — drawn out); @p pinPointMark is the joined pin's
    /// end drawn lit (under the cursor or being moved; invalid = none). The caller has begun the main
    /// render pass. The buffer holds a fixed number of vertices (lineoverlay.cpp,
    /// kMaxOverlayVerts): in a scene that would overflow it the shapes emitted last — the light
    /// markers — are left out whole, the selected light's never.
    void record(VkCommandBuffer cmd, const Camera& camera, VkDescriptorSet cameraSet,
                const std::vector<std::unique_ptr<Model>>& models, const Model* activeFigure,
                const Model* selectedModel, const std::vector<SceneLight>& lights, int selectedLight,
                const PinPointRef& pinPointMark, uint32_t frameIndex);

private:
    std::unique_ptr<VulkanPipeline> m_pipeline;
    // Host-mapped line vertices (pos+color), one buffer per frame-in-flight: record() rewrites the
    // overlay every frame, so a single shared buffer would be CPU-written while the previous
    // frame's GPU read of it is still in flight.
    std::vector<VulkanBuffer>       m_vertexBuffers;
    bool                            m_showSkeleton = false;
    std::vector<PointerLine>        m_pointerLines; // see setPointerLines
    std::vector<CameraMarker>       m_cameraMarkers; // see setCameraMarkers
};

} // namespace pose

#endif // LINEOVERLAY_H
