// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file camera.cpp
 * @brief Implementation of the orbit camera. See camera.h.
 */

#include "camera.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace pose {

namespace {
// Keep the pitch just shy of straight up/down so the view matrix never degenerates (eye
// direction parallel to the up vector). 89.9°: close enough that the Top/Bottom axis views read
// as exactly vertical (a 1° tilt visibly skews vertical edges under perspective), still far
// enough from the pole that lookAt's right vector — normalize(cross(forward, up)), of length
// sin(0.1°) ≈ 1.7e-3 before normalizing — stays numerically clean in float.
constexpr float kMinPitch = -1.56905f; // -89.9 degrees
constexpr float kMaxPitch = 1.56905f;  // +89.9 degrees
constexpr float kPi = 3.14159265f;
} // namespace

void Camera::setViewportSize(float width, float height) {
    m_viewportWidth = width > 0.0f ? width : 1.0f;
    m_viewportHeight = height > 0.0f ? height : 1.0f;
    m_aspect = (height > 0.0f) ? (width / height) : 1.0f;
    if (m_explicit) {
        return; // the headset's projection stands; the size serves the splats' footprints alone
    }
    rebuildProjection();
}

Camera::Framing Camera::defaultFraming() {
    Framing home;
    home.yaw = glm::radians(kDefaultYawDegrees);
    home.pitch = glm::radians(kDefaultPitchDegrees);
    return home;
}

Camera::Framing Camera::axisFraming(AxisView view) {
    // position() puts the eye at target + (sin yaw, ·, cos yaw): yaw 0 is +Z (front), +90° is
    // +X (right). The vertical views sit AT the pitch clamp: the eye leans a hair toward +Z (Top,
    // yaw 0) or -Z (Bottom, yaw 180°), which is what puts the scene's front at the bottom of the
    // screen in both.
    Framing f;
    switch (view) {
    case AxisView::Front:  f.yaw = 0.0f;        f.pitch = 0.0f;      break;
    case AxisView::Back:   f.yaw = kPi;         f.pitch = 0.0f;      break;
    case AxisView::Right:  f.yaw = 0.5f * kPi;  f.pitch = 0.0f;      break;
    case AxisView::Left:   f.yaw = -0.5f * kPi; f.pitch = 0.0f;      break;
    case AxisView::Top:    f.yaw = 0.0f;        f.pitch = kMaxPitch; break;
    case AxisView::Bottom: f.yaw = kPi;         f.pitch = kMinPitch; break;
    }
    return f;
}

Camera::Framing Camera::framing() const {
    Framing f;
    f.target = m_target;
    f.yaw = m_yaw;
    f.pitch = m_pitch;
    f.distance = m_distance;
    f.roll = m_roll;
    return f;
}

void Camera::setFraming(const Framing& framing) {
    m_target = framing.target;
    m_yaw = framing.yaw;
    m_pitch = std::clamp(framing.pitch, kMinPitch, kMaxPitch);
    m_distance = framing.distance > 0.0f ? framing.distance : kDefaultDistance;
    setRoll(framing.roll);
    if (m_orthographic) {
        rebuildProjection(); // the orthographic extent follows the distance
    }
}

void Camera::reset() {
    m_target = glm::vec3(0.0f, kDefaultTargetHeight, 0.0f);
    m_distance = kDefaultDistance;
    m_yaw = glm::radians(kDefaultYawDegrees);
    m_pitch = glm::radians(kDefaultPitchDegrees);
    m_roll = 0.0f;
    setOrthographic(false); // the home view is the perspective three-quarter framing
}

void Camera::setRoll(float radians) {
    if (!std::isfinite(radians)) {
        radians = 0.0f;
    }
    // Kept in (-pi, pi]: a view turned round and round does not count its turns.
    radians = std::remainder(radians, 2.0f * kPi);
    m_roll = radians <= -kPi ? radians + 2.0f * kPi : radians;
}

void Camera::setLens(float fovRadians, FovFit fit, float shiftX, float shiftY, float nearPlane, float farPlane) {
    m_fovRadians = std::clamp(fovRadians, 0.002f, 3.0f);
    m_fovFit = fit;
    m_shiftX = shiftX;
    m_shiftY = shiftY;
    m_nearPlane = std::max(nearPlane, 1.0e-4f);
    m_farPlane = std::max(farPlane, m_nearPlane + 0.01f);
    if (!m_explicit) {
        rebuildProjection();
    }
}

void Camera::resetLens() {
    m_aperture = Aperture();
    if (m_fovRadians == kDefaultFovY && m_fovFit == FovFit::Vertical && m_shiftX == 0.0f && m_shiftY == 0.0f &&
        m_nearPlane == kDefaultNear && m_farPlane == kDefaultFar) {
        return; // (the viewport's own lens already: the projection stands, bit for bit)
    }
    setLens(kDefaultFovY, FovFit::Vertical, 0.0f, 0.0f, kDefaultNear, kDefaultFar);
}

float Camera::fovY() const {
    if (m_fovFit == FovFit::Vertical || m_aspect <= 1.0f) {
        return m_fovRadians; // (a portrait picture's larger side IS its height)
    }
    return 2.0f * std::atan(std::tan(0.5f * m_fovRadians) / m_aspect);
}

glm::vec3 Camera::levelRight() const {
    return glm::vec3(std::cos(m_yaw), 0.0f, -std::sin(m_yaw));
}

void Camera::restoreFraming(const glm::vec3& target, float yaw, float pitch, float distance) {
    m_target = target;
    m_yaw = yaw;
    m_pitch = std::clamp(pitch, kMinPitch, kMaxPitch); // a hand-edited file can't tip the camera under the floor
    m_distance = distance > 0.0f ? distance : kDefaultDistance; // guard a zero/negative dolly
    if (m_orthographic) {
        rebuildProjection(); // the orthographic extent follows the distance (as dolly() and frame())
    }
}

void Camera::orbit(float deltaYaw, float deltaPitch) {
    const bool wasExplicit = m_explicit;
    m_explicit = false; // an orbit gesture returns the camera to its orbit framing
    m_yaw += deltaYaw;
    m_pitch = std::clamp(m_pitch + deltaPitch, kMinPitch, kMaxPitch);
    if (wasExplicit) {
        // The explicit projection goes with the explicit view (setOrthographic rebuilds only
        // on a change, and an explicit camera is usually perspective already).
        rebuildProjection();
    }
}

void Camera::dolly(float amount) {
    // Scale by distance so the zoom feels consistent near and far, and clamp so we
    // never cross through the target.
    m_distance = std::max(0.05f, m_distance - amount * m_distance);
    if (m_orthographic) {
        rebuildProjection(); // the orthographic extent follows the distance
    }
}

void Camera::setOrthographic(bool on) {
    if (m_orthographic == on) {
        return;
    }
    m_orthographic = on;
    rebuildProjection();
}

void Camera::pan(float deltaX, float deltaY) {
    const glm::vec3 eye = position();
    const glm::vec3 forward = glm::normalize(m_target - eye);
    glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f)));
    glm::vec3 up = glm::cross(right, forward);
    if (m_roll != 0.0f) {
        // The PICTURE's right and up (view() turns the picture by the roll).
        const float     c = std::cos(m_roll);
        const float     s = std::sin(m_roll);
        const glm::vec3 levelRight = right;
        right = c * levelRight - s * up;
        up = s * levelRight + c * up;
    }
    // Scale pan by distance so dragging covers a consistent fraction of the view.
    m_target += (-right * deltaX + up * deltaY) * m_distance;
}

void Camera::setAxisView(AxisView view) {
    const Framing axis = axisFraming(view); // (the angles alone: the target, distance and roll stay)
    m_yaw = axis.yaw;
    m_pitch = axis.pitch;
    setOrthographic(true);
}

void Camera::flip() {
    m_yaw += kPi;
}

void Camera::frame(const glm::vec3& center, float radius) {
    m_target = center;
    // The sphere must fit the view's NARROWER field: the vertical fov, or the horizontal one
    // (tan(h/2) = aspect · tan(v/2)) on a tall viewport. A 5% margin keeps it off the edges.
    // The same distance frames the orthographic view: its half-height is distance · tan(fov/2).
    const float halfV = 0.5f * fovY();
    const float halfH = std::atan(std::tan(halfV) * m_aspect);
    const float half = std::min(halfV, halfH);
    m_distance = std::max(0.05f, 1.05f * radius / std::sin(half));
    if (m_orthographic) {
        rebuildProjection();
    }
}

void Camera::setExplicitView(const glm::mat4& view, const glm::mat4& projection) {
    m_explicit = true;
    m_explicitView = view;
    m_explicitEye = glm::vec3(glm::inverse(view)[3]);
    m_projection = projection;
}

glm::vec3 Camera::position() const {
    if (m_explicit) {
        return m_explicitEye;
    }
    // Spherical -> Cartesian offset from the target.
    const float cosPitch = std::cos(m_pitch);
    const glm::vec3 offset(
        m_distance * cosPitch * std::sin(m_yaw),
        m_distance * std::sin(m_pitch),
        m_distance * cosPitch * std::cos(m_yaw));
    return m_target + offset;
}

glm::mat4 Camera::view() const {
    if (m_explicit) {
        return m_explicitView;
    }
    const glm::mat4 level = glm::lookAt(position(), m_target, glm::vec3(0.0f, 1.0f, 0.0f));
    if (m_roll == 0.0f) {
        return level;
    }
    // The camera turned clockwise about its line of sight (it looks down its -Z): the picture
    // turns counter-clockwise by as much.
    return glm::rotate(glm::mat4(1.0f), m_roll, glm::vec3(0.0f, 0.0f, 1.0f)) * level;
}

Ray Camera::screenPointToRay(float px, float py, float viewportWidth, float viewportHeight) const {
    // Pixel -> normalized device coords. Vulkan NDC is [-1,1] in x/y; because the projection
    // negates [1][1], a top-of-screen pixel (py == 0) maps to ndcY == -1 with no extra flip.
    const float ndcX = 2.0f * px / viewportWidth - 1.0f;
    const float ndcY = 2.0f * py / viewportHeight - 1.0f;

    // Unproject the near (z=0) and far (z=1) NDC points through the same matrices used to render,
    // so the ray is exactly consistent with what's on screen.
    const glm::mat4 invViewProj = glm::inverse(viewProjection());
    glm::vec4 nearPoint = invViewProj * glm::vec4(ndcX, ndcY, 0.0f, 1.0f);
    glm::vec4 farPoint = invViewProj * glm::vec4(ndcX, ndcY, 1.0f, 1.0f);
    nearPoint /= nearPoint.w;
    farPoint /= farPoint.w;

    Ray ray;
    ray.origin = glm::vec3(nearPoint);
    ray.direction = glm::normalize(glm::vec3(farPoint - nearPoint));
    return ray;
}

float Camera::orthoDepthScale() const {
    return projectionIsOrthographic() ? 1.0f / std::max(m_distance, 1.0e-3f) : 0.0f;
}

bool Camera::floorEdgeOn() const {
    return !m_explicit && m_orthographic && std::abs(m_pitch) < 1e-3f;
}

float Camera::orthoBehind() const {
    if (m_explicit || !m_orthographic) {
        return 0.0f;
    }
    return std::max(kOrthoNearReach - m_distance, 0.0f);
}

float Camera::orthographicHeight() const {
    return 2.0f * m_distance * std::tan(0.5f * fovY());
}

void Camera::rebuildProjection() {
    // GLM_FORCE_DEPTH_ZERO_TO_ONE (set in CMake) makes perspective()/ortho() emit Vulkan's
    // [0,1] depth range. Vulkan's clip-space Y also points opposite to OpenGL's, so we
    // negate [1][1] here rather than flipping the viewport — the conventional fix.
    if (m_orthographic) {
        // The extent that the perspective frustum has AT the target plane, so what sits at the
        // target keeps its on-screen size across a projection switch and dolly still zooms.
        const float halfH = m_distance * std::tan(0.5f * fovY());
        const float halfW = halfH * m_aspect;
        // The near plane never comes closer to the target than kOrthoNearReach (camera.h):
        // zoomed in past that, it lies orthoBehind() BEHIND the eye plane, so that zooming in
        // cuts nothing of the subject away. (glm's zero-to-one ortho is linear in z and takes a
        // negative near. Not zoomed in, orthoBehind() is 0 and this is the projection as it
        // always was.)
        m_projection = glm::ortho(-halfW, halfW, -halfH, halfH, m_nearPlane - orthoBehind(), m_farPlane);
    } else {
        m_projection = glm::perspective(fovY(), m_aspect, m_nearPlane, m_farPlane);
    }
    if (m_shiftX != 0.0f || m_shiftY != 0.0f) {
        // THE LENS SHIFT: the frustum moved by shares of the picture's width and height, the eye
        // and the picture plane where they were. In clip space that is a constant added to x/w
        // and y/w (-2 · shift: what was at +shift of the picture is at its middle now) — carried
        // by the z column of a perspective matrix (w = -z) and the last column of a parallel one.
        if (m_orthographic) {
            m_projection[3][0] = -2.0f * m_shiftX;
            m_projection[3][1] = -2.0f * m_shiftY;
        } else {
            m_projection[2][0] = 2.0f * m_shiftX;
            m_projection[2][1] = 2.0f * m_shiftY;
        }
    }
    // Vulkan's clip-space Y: the whole y row negated (the shift's term with it).
    m_projection[1][1] *= -1.0f;
    m_projection[2][1] *= -1.0f;
    m_projection[3][1] *= -1.0f;
}

} // namespace pose
