// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file camera.h
 * @brief The viewport's orbit camera: yaw/pitch/distance around a target point, a roll about
 *        its line of sight, and a lens.
 *
 * Pure math — no Vulkan, no Qt — so it lives in scene/ rather than rendering/ and can
 * be unit-tested in isolation. The renderer asks it for a view-projection matrix each
 * frame; input handling (drag to orbit, wheel to dolly) calls the orbit/dolly/pan
 * mutators. The projection is built for Vulkan's clip space: depth in [0, 1] and the
 * Y axis flipped (see CMake's GLM_FORCE_DEPTH_ZERO_TO_ONE plus the explicit Y negation).
 */

#ifndef CAMERA_H
#define CAMERA_H

#include "ray.h" // the picking ray screenPointToRay() builds

#include <glm/glm.hpp>

namespace pose {

/// The six axis-aligned views, in Blender's numpad convention: Front looks at the scene from +Z
/// (the side a default-imported figure faces), Right from +X (screen-right in the front view, so
/// it shows a figure's LEFT side, as in every DCC), Top from above with the front at the bottom
/// of the screen; Back/Left/Bottom are the opposite sides (Bottom keeps the front at the bottom,
/// mirroring X — the top view seen through the floor).
enum class AxisView { Front, Back, Right, Left, Top, Bottom };

/**
 * @class Camera
 * @brief Orbit-style viewport camera producing Vulkan-ready view/projection matrices.
 */
class Camera {
public:
    /// Recomputes the projection for a new viewport aspect ratio (call on resize). Under an
    /// explicit view (a VR eye) only the size is recorded — the splat pass reads its footprints
    /// off it — and the given projection is kept: rebuilt from the orbit fov here, each eye lost
    /// its tracked off-centre frustum to the desktop's symmetric 50° one, and the stereo broke.
    void setViewportSize(float width, float height);

    /// A FRAMING: where the orbit stands — its aim point, its two angles, its distance — and the
    /// view's ROLL about its own line of sight. What a named view remembers when the viewport
    /// leaves it, and is given back when it returns (VulkanWindow's view memory); the projection
    /// (perspective or orthographic, the lens) is no part of it.
    struct Framing {
        glm::vec3 target{0.0f, 0.9f, 0.0f}; ///< (= kDefaultTargetHeight)
        float     yaw = 0.0f;      ///< radians, about the world's up axis (0 = the eye at +Z)
        float     pitch = 0.0f;    ///< radians above the horizon
        float     distance = 2.6f; ///< (= kDefaultDistance)
        float     roll = 0.0f;     ///< radians, about the line of sight (see setRoll())
        bool operator==(const Framing& o) const {
            return target == o.target && yaw == o.yaw && pitch == o.pitch && distance == o.distance && roll == o.roll;
        }
    };
    /// The framing as it stands, and one put back (the pitch held inside its clamp, a distance of
    /// nothing replaced by the default; an orthographic projection's extent follows).
    Framing framing() const;
    void    setFraming(const Framing& framing);
    /// THE DEFAULT FRAMINGS — what the Home button returns a view to: the perspective view's
    /// three-quarter look at a standing figure, and each axis view's square-on look at the same
    /// point from the same distance, unrolled.
    static Framing defaultFraming();
    static Framing axisFraming(AxisView view);

    /// Restores the default framing (target/distance/yaw/pitch, no roll) — the "home" view the
    /// viewport starts at — in perspective. The lens is left alone.
    void reset();

    /// Restores an ABSOLUTE framing (the .pss load path puts back a saved camera): target + orbit
    /// angles (radians) + distance. The projection's KIND is left to setOrthographic(); an
    /// orthographic one's extent follows the new distance.
    void restoreFraming(const glm::vec3& target, float yaw, float pitch, float distance);

    /// Orbit around the target by the given yaw/pitch deltas (radians).
    void orbit(float deltaYaw, float deltaPitch);

    /// Move toward/away from the target. Positive @p amount zooms in.
    void dolly(float amount);

    /// Slide the target (and eye) within the view plane (along the picture's own right and up:
    /// a rolled view pans the way it is seen).
    void pan(float deltaX, float deltaY);

    /// ROLL: the view turned about its own line of sight — positive = the camera turned
    /// clockwise as seen from behind it, so the picture turns counter-clockwise. A scene camera
    /// carries it as its Roll (the viewport's own views keep none). The angle is kept in
    /// (-pi, pi].
    void  setRoll(float radians);
    float rollAngle() const { return m_roll; }

    /// Snaps the orbit to an axis-aligned view, keeping the target, the distance and the roll, and
    /// switches the projection to ORTHOGRAPHIC — a true elevation/plan drawing with no vanishing lines
    /// (the floor is edge-on in the side views), the way a DCC's fixed side cameras work.
    void setAxisView(AxisView view);

    /// Rotates the orbit exactly 180° about the world up axis — the view from the opposite side —
    /// keeping the pitch, target, distance, and projection (an orthographic front becomes an
    /// orthographic back).
    void flip();

    /// Re-aims at @p center and sets the distance so a sphere of @p radius fills the view (its
    /// narrower dimension, with a small margin), keeping the orbit angles — "frame selected".
    void frame(const glm::vec3& center, float radius);

    /// Perspective (the default) or orthographic projection. The orthographic half-height is
    /// distance · tan(fov/2), so the framing at the target plane is identical across a switch
    /// and dolly still zooms. orbit() leaves the projection as it is: which view a turn belongs
    /// to — an axis view does not turn at all and stays orthographic — is the caller's to say.
    void setOrthographic(bool on);
    /// The ORBIT camera's mode, as setOrthographic / setAxisView / orbit left it — what the view
    /// picker shows and a project saves. It says nothing of an EXPLICIT view (setExplicitView),
    /// whose projection is whatever was given: a renderer asks projectionIsOrthographic().
    bool orthographic() const { return m_orthographic; }
    /// Whether the projection IN FORCE is orthographic: the orbit's mode, or — under an explicit
    /// view — the given matrix's own kind (an orthographic matrix's last row is (0, 0, 0, 1)).
    /// The ONE answer for everything that draws through the camera: the splats' footprints, the
    /// cartoon record's depth and the passes that decode it must not come to disagree.
    bool projectionIsOrthographic() const { return m_explicit ? m_projection[3][3] > 0.5f : m_orthographic; }
    /// THE CARTOON RECORD'S DEPTH UNIT in an orthographic view: one over the camera's distance
    /// (the scene pass records 2 - distance × this, and the line passes decode it with the same
    /// number: shaders/include/toon_record.glsl) — and 0 in a perspective view, which records
    /// 1 / distance and needs none. One definition for the side that records (cameraubo.cpp) and
    /// the side that decodes (the renderer's line passes).
    float orthoDepthScale() const;
    /// True in an orthographic SIDE view (pitch 0: the Front / Back / Left / Right keys), where
    /// the floor plane is seen exactly edge-on: the grid has nothing to draw there (every eye ray
    /// is level) and the line overlay draws the floor as the one line it is.
    bool floorEdgeOn() const;
    /// The projection as built (perspective or orthographic — or the explicit one in VR Mode).
    const glm::mat4& projection() const { return m_projection; }
    /// The viewport the projection was built for (pixels): the splat pass sizes its footprints by it.
    float viewportWidth() const { return m_viewportWidth; }
    float viewportHeight() const { return m_viewportHeight; }

    /// THE LENS. The viewport's own views look through a fixed one (kDefaultFovY, measured up
    /// the picture). A SCENE CAMERA's (scenecamera.h) is set here while the viewport looks through
    /// it: a field of view measured along the picture's LARGER side (FovFit::LargerSide — a real
    /// lens on a real sensor, the same whichever way the picture is turned), a lens SHIFT (the
    /// frustum moved sideways and up by shares of the picture's width and height: + = sees
    /// further right / higher, the picture's lines staying parallel), the clip planes, and the
    /// APERTURE — which this camera only CARRIES, for a render engine (the rasterized picture is
    /// sharp throughout). resetLens() is the viewport's own lens again.
    enum class FovFit { Vertical, LargerSide };
    struct Aperture {
        float radius = 0.0f;        ///< metres; 0 = no depth of field
        float focusDistance = 2.6f; ///< metres
        int   blades = 0;           ///< 0 = round
        float bladeRotation = 0.0f; ///< radians
        float ratio = 1.0f;         ///< the blur's height over its width (an anamorphic lens: 2)
        bool operator==(const Aperture& o) const {
            return radius == o.radius && focusDistance == o.focusDistance && blades == o.blades &&
                   bladeRotation == o.bladeRotation && ratio == o.ratio;
        }
    };
    void setLens(float fovRadians, FovFit fit, float shiftX, float shiftY, float nearPlane, float farPlane);
    void setAperture(const Aperture& aperture) { m_aperture = aperture; }
    void resetLens();
    const Aperture& aperture() const { return m_aperture; }
    /// The field of view as the lens was given (setLens) and how it is fitted; the shift.
    float  lensFov() const { return m_fovRadians; }
    FovFit lensFit() const { return m_fovFit; }
    float  shiftX() const { return m_shiftX; }
    float  shiftY() const { return m_shiftY; }

    /// The lens, for a renderer that builds its own projection (a render engine's camera): the
    /// VERTICAL field of view for the viewport as it is sized, the clip planes, and an
    /// orthographic view's full height in world units (2 · distance · tan(fov / 2) —
    /// rebuildProjection's own rule).
    float fovY() const;
    float nearPlane() const { return m_nearPlane; }
    float farPlane() const { return m_farPlane; }
    float orthographicHeight() const;
    /// The world direction that is LEVEL and to the right of the view, whatever the roll (the
    /// floor's line in an orthographic side view runs along it).
    glm::vec3 levelRight() const;

    /// ZOOMING AN ORTHOGRAPHIC VIEW IN MUST NOT CUT THE SUBJECT OPEN. In such a view the orbit
    /// distance is the ZOOM (the picture's half height is distance · tan(fov / 2)), so zooming in
    /// walks the eye — and a near plane just in front of it — into the scene: a side view zoomed
    /// in on the torso cut the arm in front of it open, and a face close-up from the front cut
    /// the face. A parallel projection has no vanishing point at the eye: the eye plane is only
    /// where the picture's scale is taken. So the orthographic near plane never comes CLOSER TO
    /// THE TARGET than kOrthoNearReach — the home view's distance: zoomed in further, the clip
    /// volume begins orthoBehind() BEHIND the eye plane (as if the camera had stayed where it
    /// stood and only the lens had closed in), and screenPointToRay starts its rays there. At
    /// that distance and beyond the near plane is where it always was, nearPlane() ahead of the
    /// eye — bit for bit the same projection. (Not "everything behind the eye": the first cut
    /// began the volume a fixed 100 m back, and a view from inside a room or an environment
    /// capture then showed the wall BEHIND the viewer over the whole picture.) view(), position()
    /// and distance() are untouched: what is shaded, sized or measured from the eye does not
    /// move. A renderer that builds its own orthographic camera (the render export) must start
    /// orthoBehind() further back along the view too, or it clips where the viewport does not.
    static constexpr float kOrthoNearReach = 2.6f; // = kDefaultDistance, the home view's
    /// How far behind the eye plane the clip volume of the projection in force begins (metres):
    /// max(kOrthoNearReach - distance, 0) in an orbit camera's orthographic view, 0 in a
    /// perspective view and under an explicit one.
    float orthoBehind() const;

    const glm::vec3& target() const { return m_target; }
    float            pitch() const { return m_pitch; }
    float            yaw() const { return m_yaw; }
    float            distance() const { return m_distance; }

    /// An EXPLICIT view: @p view (world -> eye) and @p projection as given, bypassing the orbit
    /// framing — a VR eye as the headset tracked it (rendering/vreyeview.h), whose off-centre
    /// frustum and pose no orbit state can express. The orbit members are left untouched; the
    /// object just answers view()/viewProjection()/position() from the given matrices until
    /// orbit() is called — the one mutator that returns it to its orbit framing and projection
    /// (dolly, pan, frame and the axis views move the orbit members under the explicit view,
    /// unseen). The renderer makes a throwaway Camera per eye this way, so the desktop camera
    /// never carries VR state.
    void setExplicitView(const glm::mat4& view, const glm::mat4& projection);

    glm::mat4 view() const;
    glm::mat4 viewProjection() const { return m_projection * view(); }
    glm::vec3 position() const;

    /// Builds a world-space picking ray through the pixel (@p px, @p py) of a viewport of size
    /// @p viewportWidth x @p viewportHeight. Pixel coords are top-left origin, y down — matching
    /// both Qt mouse coords and Vulkan's framebuffer convention (the projection's Y-flip already
    /// accounts for the sign), so no extra flip is needed. The direction is normalized. THE
    /// ORIGIN is the pixel's point on the projection's NEAR PLANE: just in front of the eye —
    /// except in an orthographic view zoomed in past kOrthoNearReach, where it lies
    /// orthoBehind() behind the eye plane, so the ray meets everything the view draws; it is not
    /// "the eye" there (use position()).
    Ray screenPointToRay(float px, float py, float viewportWidth, float viewportHeight) const;

private:
    void rebuildProjection();

    /// The viewport's own lens: 50 degrees up the picture.
    static inline const float kDefaultFovY = glm::radians(50.0f);
    static constexpr float kDefaultNear = 0.05f;
    static constexpr float kDefaultFar = 1000.0f;

    // Defaults framed for a standing figure imported at the origin (feet at y=0, ~1.8 units tall):
    // aim at mid-torso and sit close enough that the whole body loads centered in the view. Targeting
    // the floor/feet (y=0) at a larger distance is what left the figure high and pushed back in frame.
    // Named so the initial framing and reset() can't drift apart — reset() is the viewport's Home button.
    static constexpr float kDefaultTargetHeight = 0.9f; // ~mid-torso of a standing figure
    static constexpr float kDefaultDistance = 2.6f;
    static constexpr float kDefaultYawDegrees = 25.0f;   // around the world up axis; slight three-quarter view
    static constexpr float kDefaultPitchDegrees = 10.0f; // just above the horizon — a gentle look-down

    glm::vec3 m_target = glm::vec3(0.0f, kDefaultTargetHeight, 0.0f);
    float m_distance = kDefaultDistance;
    float m_yaw = glm::radians(kDefaultYawDegrees);
    float m_pitch = glm::radians(kDefaultPitchDegrees);
    float m_roll = 0.0f;                 // see setRoll()
    float m_fovRadians = kDefaultFovY;   // the lens's field of view, measured as m_fovFit says
    FovFit m_fovFit = FovFit::Vertical;
    float m_shiftX = 0.0f;               // the lens shift (shares of the picture's width / height)
    float m_shiftY = 0.0f;
    Aperture m_aperture;                 // carried for a render engine (see THE LENS)
    float m_aspect = 1.0f;
    float m_viewportWidth = 1.0f;
    float m_viewportHeight = 1.0f;
    float m_nearPlane = kDefaultNear;
    float m_farPlane = kDefaultFar;
    bool  m_orthographic = false; // see setOrthographic(); the projection depends on m_distance then
    glm::mat4 m_projection = glm::mat4(1.0f);

    // setExplicitView: the given view matrix and the eye it implies (its inverse's translation).
    bool      m_explicit = false;
    glm::mat4 m_explicitView = glm::mat4(1.0f);
    glm::vec3 m_explicitEye = glm::vec3(0.0f);
};

} // namespace pose

#endif // CAMERA_H
