#include "EditorCamera.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "Window.h"

namespace {
constexpr float kLookSensitivityDegreesPerPixel = 0.15f;
constexpr float kNearPlane = 0.1f;
constexpr float kFarPlane = 5000.0f;
constexpr float kFieldOfViewDegrees = 60.0f;
constexpr double kDollyDistanceRatioPerStep = 0.8;
} // namespace

void EditorCameraGestureState::Cancel() {
    m_active = EditorCameraGesture::None;
    m_waitForRelease = true;
}

void EditorCameraGestureState::Update(const EditorCameraGestureInput &input) {
    const bool rightPressed = input.rightDown && !m_rightWasDown;
    const bool middlePressed = input.middleDown && !m_middleWasDown;
    m_rightWasDown = input.rightDown;
    m_middleWasDown = input.middleDown;

    if (!input.focused || input.cancel) {
        Cancel();
        // A released button observed while another panel owns focus already
        // satisfies the release boundary. A fresh navigation press may focus
        // Scene directly; only a held pre-existing press must wait.
        if (!input.rightDown && !input.middleDown)
            m_waitForRelease = false;
        return;
    }
    if (m_waitForRelease) {
        if (!input.rightDown && !input.middleDown)
            m_waitForRelease = false;
        return;
    }
    if ((m_active == EditorCameraGesture::Look && !input.rightDown) ||
        (m_active == EditorCameraGesture::Pan && !input.middleDown)) {
        m_active = EditorCameraGesture::None;
        return;
    }
    if (m_active != EditorCameraGesture::None || !input.canStart || input.leftDown)
        return;
    // Simultaneous buttons are ambiguous: leave that press to editing.
    if (rightPressed && !input.middleDown)
        m_active = EditorCameraGesture::Look;
    else if (middlePressed && !input.rightDown)
        m_active = EditorCameraGesture::Pan;
}

bool EditorCameraCanDolly(const EditorCameraGestureInput &input, EditorCameraGesture active, bool editing) {
    return editing && input.focused && input.canStart && !input.cancel &&
           active == EditorCameraGesture::None && !input.leftDown && !input.rightDown && !input.middleDown;
}

glm::vec3 EditorCamera::Forward() const {
    if (m_2d)
        return {0, 0, -1};
    if (m_pitchDegrees == -90.f)
        return -m_basis[1];
    const float yaw = glm::radians(m_yawDegrees);
    const float pitch = glm::radians(m_pitchDegrees);
    return glm::normalize(m_basis *
        glm::vec3(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)));
}

glm::vec3 EditorCamera::Right() const {
    if (m_2d) return {1,0,0};
    if (m_pitchDegrees == -90.f) {
        const float yaw = glm::radians(m_yawDegrees);
        return m_basis * glm::vec3(-std::cos(yaw), 0, std::sin(yaw));
    }
    return glm::normalize(glm::cross(Forward(), m_basis[1]));
}

glm::vec3 EditorCamera::Up() const {
    return glm::normalize(glm::cross(Right(), Forward()));
}



void EditorCamera::UpdateLocal(float deltaSeconds, bool lookActive, int mouseDeltaX, int mouseDeltaY,
                               bool fast, const glm::vec3 &movementAxes) {
    if (m_2d || !lookActive)
        return;
    m_yawDegrees -= static_cast<float>(mouseDeltaX) * kLookSensitivityDegreesPerPixel;
    m_pitchDegrees -= static_cast<float>(mouseDeltaY) * kLookSensitivityDegreesPerPixel;
    m_pitchDegrees = std::clamp(m_pitchDegrees, m_radius ? -90.0f : -89.0f, 89.0f);

    glm::vec3 move = Forward() * movementAxes.z;
    move += Right() * movementAxes.x;
    move += m_basis[1] * movementAxes.y;
    if (glm::length(move) > 0.0f) {
        const double altitude = m_radius ? glm::length(glm::dvec3(m_position) - m_centre) - m_radius : 0;
        const float scale = float(std::max(1., altitude / 100.));
        m_position += glm::normalize(move) * m_moveSpeed * scale * (fast ? 4.0f : 1.0f) * deltaSeconds;
    }
}

void EditorCamera::Orbit(glm::vec3 pivot, int dx, int dy) {
    if (m_2d || (!dx && !dy))
        return;
    // Preserve the entire view-space offset, including off-centre selections.
    const auto basis = [this] { return glm::mat3(Right(), Up(), Forward()); };
    const glm::vec3 local = glm::transpose(basis()) * (pivot - m_position);
    UpdateLocal(0, true, dx, dy, false, glm::vec3(0));
    m_position = pivot - basis() * local;
}

void EditorCamera::ShiftOrigin(glm::dvec3 delta) {
    if (m_radius) m_centre -= delta;
    m_position = glm::vec3(glm::dvec3(m_position) - delta);
    if (m_2d)
        m_savedPosition = glm::vec3(glm::dvec3(m_savedPosition) - delta);
}

glm::mat4 EditorCamera::ViewMatrix() const {
    if (!m_2d && (m_radius || m_basis != glm::mat3(1)))
        return glm::translate(glm::lookAt(glm::vec3(0), Forward(), Up()), -m_position);
    return glm::lookAt(m_position, m_position + Forward(), glm::vec3(0.0f, 1.0f, 0.0f));
}

glm::mat4 EditorCamera::ProjectionMatrix(float aspectRatio) const {
    if (m_2d)
        return glm::ortho(-m_orthoHeight * .5f * aspectRatio, m_orthoHeight * .5f * aspectRatio,
                          -m_orthoHeight * .5f, m_orthoHeight * .5f, kNearPlane, kFarPlane);
    if (m_radius) {
        const double d = glm::length(glm::dvec3(m_position) - m_centre);
        // Retain the near-ground lens. In orbit, spend the available
        // depth range on the globe instead of empty space near the eye.
        const double shell = m_radius + m_relief;
        const double near = std::max(double(kNearPlane), .08 * (d - shell));
        const double far = std::max(double(kFarPlane), d + 1.05 * shell);
        return glm::perspective(glm::radians(kFieldOfViewDegrees), aspectRatio, float(near), float(far));
    }
    return glm::perspective(glm::radians(kFieldOfViewDegrees), aspectRatio, kNearPlane, kFarPlane);
}

void EditorCamera::LookAt(const glm::vec3 &point, float distance) {
    if (m_2d) {
        m_position = {point.x, point.y, point.z + 10};
        m_focusDistance = 10;
        m_orthoHeight = std::max(.1f, distance * 2);
        return;
    }
    m_focusDistance = std::max(distance, kNearPlane);
    m_position = point - Forward() * m_focusDistance;
}

void EditorCamera::Pan(int mouseDeltaX, int mouseDeltaY, int viewportHeight) {
    if (viewportHeight <= 0)
        return;
    const float metresPerPixel = m_2d ? m_orthoHeight / viewportHeight
                                      : 2.0f * m_focusDistance *
                                            std::tan(glm::radians(kFieldOfViewDegrees) * 0.5f) /
                                            static_cast<float>(viewportHeight);
    m_position += metresPerPixel *
                  (-Right() * static_cast<float>(mouseDeltaX) + Up() * static_cast<float>(mouseDeltaY));
}

void EditorCamera::Dolly(float wheelSteps) {
    if (m_2d) {
        if (std::isfinite(wheelSteps))
            m_orthoHeight =
                float(std::exp(std::clamp(std::log(double(m_orthoHeight)) + double(wheelSteps) * std::log(.8),
                                          std::log(.01), std::log(1e6))));
        return;
    }
    if (!std::isfinite(wheelSteps) || wheelSteps == 0.0f || !std::isfinite(m_focusDistance) ||
        m_focusDistance <= 0.0f)
        return;
    const auto forward = Forward();
    if (!std::isfinite(forward.x) || !std::isfinite(forward.y) || !std::isfinite(forward.z) ||
        !std::isfinite(m_position.x) || !std::isfinite(m_position.y) || !std::isfinite(m_position.z))
        return;

    const double current = m_focusDistance;
    // Clamp in log-distance space before exponentiating: precise fractional
    // wheels remain reversible away from the bounds, while huge finite deltas
    // cannot overflow or pass through the focus. Preserve an existing frame
    // beyond the far-plane limit until an inward step brings it into range.
    const double minimum = std::min(current, static_cast<double>(kNearPlane));
    const double maximum = std::max(current, static_cast<double>(kFarPlane));
    const double logarithm =
        std::clamp(std::log(current) + static_cast<double>(wheelSteps) * std::log(kDollyDistanceRatioPerStep),
                   std::log(minimum), std::log(maximum));
    const float next = static_cast<float>(std::clamp(std::exp(logarithm), minimum, maximum));
    m_position += forward * (m_focusDistance - next);
    m_focusDistance = next;
}

namespace {
// Parallel transport the local frame, including at the poles. No world-up
// cross product or choice of cube face is needed. Keep the screen's right
// axis for the otherwise ambiguous antipodal case.
using V = glm::dvec3;
glm::dquat Swing(V from, V to, V right, double fraction = 1.) {
    from = glm::normalize(from);
    to = glm::normalize(to);
    const V axis = glm::cross(from, to);
    const double length = glm::length(axis);
    const double dot = glm::dot(from, to);
    if (length < 1e-10)
        return dot > 0 ? glm::dquat(1,0,0,0) : glm::angleAxis(glm::radians(180.) * fraction, glm::normalize(right));
    return glm::angleAxis(std::atan2(length, dot) * fraction, axis / length);
}
glm::mat3 Rotated(glm::dquat q, glm::mat3 basis) {
    return glm::mat3(glm::mat3_cast(glm::normalize(q * glm::quat_cast(glm::dmat3(basis)))));
}
} // namespace

void EditorCamera::LeaveSurfaceView() {
    ClearGlobe();
    m_basis = glm::mat3(1);
    m_pitchDegrees = std::max(-89.f, m_pitchDegrees);
}

void EditorCamera::SetGlobe(V centre, double radius, double relief) {
    m_centre = centre;
    m_radius = radius;
    m_relief = relief;
}

double EditorCamera::FitDistance(float aspect) const {
    const double half = std::atan(std::clamp(double(aspect), .05, 1.) *
                                  std::tan(glm::radians(double(kFieldOfViewDegrees)) * .5));
    return 1.14 * (m_radius + m_relief) / std::sin(half);
}

bool EditorCamera::InOrbit() const {
    if (m_2d || !m_radius) return false;
    // A local construction site can occupy a radius of min(128 m, R/8).
    // Keep at least its diameter editable when zooming out to see approaches.
    // Otherwise the landing gesture consumes the click meant to place a road.
    const double siteDiameter = std::min(256., .25 * m_radius);
    const double orbitHeight = std::max(siteDiameter, .07 * m_radius);
    return glm::length(V(m_position) - m_centre) > m_radius + m_relief + orbitHeight;
}

void EditorCamera::FrameGlobe(V surface, float aspect) {
    if (m_2d || !m_radius) return;
    V axis = surface - m_centre;
    if (glm::length(axis) < 1e-8) axis = -V(Forward());
    axis = glm::normalize(axis);
    const double d = FitDistance(aspect);
    m_basis = Rotated(Swing(m_basis[1], axis, Right()), m_basis);
    m_pitchDegrees = -90;
    m_position = glm::vec3(m_centre + axis * d);
    m_focusDistance = float(d - m_radius);
}

void EditorCamera::FocusGround(V surface, double range) {
    if (m_2d || !m_radius || glm::distance(surface, m_centre) < 1e-8) return;
    m_basis = Rotated(Swing(m_basis[1], surface - m_centre, Right()), m_basis);
    m_pitchDegrees = -71;
    LookAt(glm::vec3(surface), float(range));
}

void EditorCamera::Approach(V surface, float wheel, float aspect) {
    if (!m_radius || m_2d || !std::isfinite(wheel) || !wheel) return;
    const V radial = surface - m_centre;
    const V from = V(m_position) - surface;
    const double distance = glm::length(from);
    if (!(distance > 0 && glm::length(radial) > 0)) return;
    const double minimum = std::max(.35, 4. * glm::length(surface) * std::numeric_limits<float>::epsilon());
    const double scale = std::max(std::min(1., minimum / distance),
                                  std::pow(kDollyDistanceRatioPerStep, std::clamp(double(wheel), -160., 160.)));
    // Apply the same rotation to the eye about the hit and to the camera.
    // Perspective division then keeps even an off-centre wheel target fixed.
    const double weight = 1. - std::min(scale, 1. / scale);
    const auto turn = Swing(m_basis[1], radial, Right(), weight);
    const double next = distance * scale;
    const double region = glm::smoothstep(.01, .45, next / m_radius);
    const float pitch = wheel < 0 ? glm::mix(m_pitchDegrees, -90.f, float(region * weight)) :
        m_pitchDegrees < -71.f && distance > .01 * m_radius
            ? glm::mix(m_pitchDegrees, -71.f, float((1. - region) * weight)) : m_pitchDegrees;
    const auto tilt = glm::angleAxis(glm::radians(double(pitch - m_pitchDegrees)), glm::normalize(V(Right())));
    const V eye = surface + turn * (tilt * from) * scale;
    if (wheel < 0 && glm::distance(eye, m_centre) >= FitDistance(aspect)) {
        FrameGlobe(surface, aspect);
        return;
    }
    m_basis = Rotated(turn, m_basis);
    m_pitchDegrees = pitch;
    m_position = glm::vec3(eye);
    m_focusDistance = float(std::max(.1, glm::dot(surface - eye, V(Forward()))));
}

void EditorCamera::TurnGlobe(V axis, double angle) {
    if (m_2d || !m_radius || !angle || glm::length(axis) < 1e-10) return;
    const auto rotation = glm::angleAxis(angle, glm::normalize(axis));
    m_position = glm::vec3(m_centre + rotation * (V(m_position) - m_centre));
    m_basis = Rotated(rotation, m_basis);
}

void EditorCamera::OrbitGlobe(int dx, int dy) {
    TurnGlobe(Up(), -glm::radians(double(dx) * kLookSensitivityDegreesPerPixel));
    TurnGlobe(Right(), -glm::radians(double(dy) * kLookSensitivityDegreesPerPixel));
}

void EditorCamera::PanGlobe(int dx, int dy, int height) {
    if (m_2d || !m_radius || height < 1 || (!dx && !dy)) return;
    const double angle = 2. * m_focusDistance * std::tan(glm::radians(double(kFieldOfViewDegrees)) * .5)
                         / (height * m_radius);
    // Dragging the surface translates the view along a great circle,
    // retaining altitude and roll in the transported local frame.
    const V right(Right()), normal(m_basis[1]);
    const V shift = -double(dx) * right + double(dy) * glm::cross(normal, right);
    TurnGlobe(glm::cross(normal, shift), glm::length(shift) * angle);
}

void EditorCamera::SetSurfaceView(glm::mat3 basis, glm::vec3 target, float distance) {
    Set2D(false);
    SetPose({}, 180, -71);
    m_basis = basis;
    LookAt(target, distance);
}

void EditorCamera::SetPose(const glm::vec3 &position, float yawDegrees, float pitchDegrees) {
    m_basis = glm::mat3(1);
    m_position = position;
    m_yawDegrees = yawDegrees;
    m_pitchDegrees = std::clamp(pitchDegrees, -89.0f, 89.0f);
}

void EditorCamera::PixelRay(int pixelX, int pixelY, int viewportWidth, int viewportHeight,
                            glm::vec3 &outOrigin, glm::vec3 &outDirection) const {
    const float aspect =
        static_cast<float>(std::max(viewportWidth, 1)) / static_cast<float>(std::max(viewportHeight, 1));
    const float ndcX =
        (2.0f * (static_cast<float>(pixelX) + 0.5f) / static_cast<float>(std::max(viewportWidth, 1))) - 1.0f;
    const float ndcY =
        1.0f - (2.0f * (static_cast<float>(pixelY) + 0.5f) / static_cast<float>(std::max(viewportHeight, 1)));
    if (m_2d) {
        outOrigin = m_position + Right() * (ndcX * m_orthoHeight * .5f * aspect) +
                    Up() * (ndcY * m_orthoHeight * .5f);
        outDirection = Forward();
        return;
    }
    const float tanHalf = std::tan(glm::radians(kFieldOfViewDegrees) * 0.5f);
    outOrigin = m_position;
    outDirection = glm::normalize(Forward() + Right() * (ndcX * tanHalf * aspect) + Up() * (ndcY * tanHalf));
}

void EditorCamera::Set2D(bool enabled) {
    if (m_2d == enabled)
        return;
    if (enabled) {
        m_savedPosition = m_position;
        m_savedYaw = m_yawDegrees;
        m_savedPitch = m_pitchDegrees;
        m_savedFocus = m_focusDistance;
        m_position = {0, 0, 10};
        m_focusDistance = 10;
    } else {
        m_position = m_savedPosition;
        m_yawDegrees = m_savedYaw;
        m_pitchDegrees = m_savedPitch;
        m_focusDistance = m_savedFocus;
    }
    m_2d = enabled;
}
