#pragma once

#include <glm/glm.hpp>

class Window;

enum class EditorCameraGesture { None, Look, Pan };

// Viewport press ownership is retained until release. A press begun over a
// panel cannot become a camera drag by moving out of that panel while held.
struct EditorCameraGestureInput {
    bool focused = true;
    bool canStart = true;
    bool cancel = false;
    bool rightDown = false;
    bool middleDown = false;
    bool leftDown = false;
};

class EditorCameraGestureState {
  public:
    void Update(const EditorCameraGestureInput &input);
    void Cancel();
    EditorCameraGesture Active() const {
        return m_active;
    }

  private:
    EditorCameraGesture m_active = EditorCameraGesture::None;
    bool m_rightWasDown = false;
    bool m_middleWasDown = false;
    bool m_waitForRelease = false;
};

// Wheel motion is instantaneous rather than a captured gesture. Reuse the
// viewport/UI eligibility from the drag controller, and leave wheel input
// with a panel, text field, active drag or the running game.
bool EditorCameraCanDolly(const EditorCameraGestureInput &input, EditorCameraGesture active, bool editing);

// Milestone 28: the editor's free-flying viewport camera. Independent of
// any player: it has no gravity, no collision and no "up" beyond its own
// authored orientation, so it works the same over a flat floor or around
// a planet. Right mouse button held: mouse look + WASD/QE fly (Shift for
// speed). Middle mouse drag pans in the camera's view plane; wheel motion
// dollies toward/away from the focus. Left click is left for selection
// (see EditorApplication).
class EditorCamera {
  public:
    void Set2D(bool enabled);
    bool Is2D() const {
        return m_2d;
    }
    float OrthographicHeight() const {
        return m_orthoHeight;
    }

    // Editor-owned physical inputs, independent of a project's gameplay map.
    // Axes are right, world-up and forward. Gesture ownership is decided by
    // the caller; inactive navigation never rotates or moves the camera.
    void UpdateLocal(float deltaSeconds, bool lookActive, int mouseDeltaX, int mouseDeltaY, bool fast,
                     const glm::vec3 &movementAxes);

    void Orbit(glm::vec3 pivot, int dx, int dy);
    glm::mat4 ViewMatrix() const;
    glm::mat4 ProjectionMatrix(float aspectRatio) const;
    glm::vec3 Position() const {
        return m_position;
    }
    glm::vec3 Forward() const;
    glm::vec3 Right() const;
    glm::vec3 Up() const;
    glm::vec3 Focus() const {
        return m_position + Forward() * m_focusDistance;
    }
    float FocusDistance() const {
        return m_focusDistance;
    }

    // Drag the viewed scene with the pointer. The screen-space scale is
    // derived from this perspective camera at its most recent focus depth;
    // camera and focus translate equally, without changing orientation.
    void Pan(int mouseDeltaX, int mouseDeltaY, int viewportHeight);

    // Positive wheel steps approach the current focus; negative steps retreat.
    // Fractional steps scale the remaining distance exponentially (0.8 per
    // step), keeping the focus fixed and preserving orientation and lens.
    // Normal distance is bounded to 0.1..5000; a farther existing frame may
    // approach smoothly but cannot retreat farther. Zero/nonfinite input is
    // ignored, and finite extremes saturate without crossing the focus.
    void Dolly(float wheelSteps);

    // Moves the camera to look at `point` from `distance` away along its
    // current forward direction.
    void LookAt(const glm::vec3 &point, float distance);
    // Only the authoring viewport binds this scene-local sphere. Picking
    // supplies the actual terrain point, rather than a tile or gravity owner.
    void SetGlobe(glm::dvec3 centre, double radius, double relief);
    void ClearGlobe() { m_radius = 0; }
    bool InOrbit() const;
    void FrameGlobe(glm::dvec3 surface, float aspect);
    void Approach(glm::dvec3 surface, float wheel, float aspect);
    void OrbitGlobe(int dx, int dy);
    void PanGlobe(int dx, int dy, int height);
    void FocusGround(glm::dvec3 surface, double range);
    void SetSurfaceView(glm::mat3 basis, glm::vec3 target, float distance);
    // A different scene must not inherit the last planet's radial axes.
    void LeaveSurfaceView();
    void SetPose(const glm::vec3 &position, float yawDegrees, float pitchDegrees);

    // Translate editor-owned positions after a validated world-chart change.
    // Subtract in binary64 before returning to the local float geometry frame.
    void ShiftOrigin(glm::dvec3 delta);

    // A world-space ray through a viewport pixel (top-left origin).
    void PixelRay(int pixelX, int pixelY, int viewportWidth, int viewportHeight, glm::vec3 &outOrigin,
                  glm::vec3 &outDirection) const;

    float MoveSpeed() const {
        return m_moveSpeed;
    }
    void SetMoveSpeed(float metresPerSecond) {
        m_moveSpeed = metresPerSecond;
    }

  private:
    double FitDistance(float aspect) const;
    void TurnGlobe(glm::dvec3 axis, double angle);
    glm::dvec3 m_centre{0};
    double m_radius = 0, m_relief = 0;
    bool m_2d = false;
    glm::mat3 m_basis{1};
    float m_orthoHeight = 10;
    glm::vec3 m_savedPosition{0};
    float m_savedYaw = 0, m_savedPitch = 0, m_savedFocus = 8;
    glm::vec3 m_position{0.0f, 30.0f, -20.0f};
    float m_yawDegrees = 0.0f;
    float m_pitchDegrees = -30.0f;
    float m_moveSpeed = 12.0f;
    float m_focusDistance = 8.0f;
};
