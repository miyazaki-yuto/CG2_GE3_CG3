#pragma once
#include "Vector3.h"

#include <functional>

// Walking and flying through a map in the editor, the way Minecraft's creative mode feels:
// WASD, Shift to run, Space to jump, Space twice to start or stop flying, Space/Ctrl to rise and
// fall while flying. Knows nothing about the editor or the GPU, so it can be tested on its own.
class MapWalker {
  public:
    struct Input {
        bool forward = false, back = false, left = false, right = false;
        bool sprint = false;
        bool jumpHeld = false, jumpPressed = false; // Pressed: this frame only.
        bool descend = false;
        float lookX = 0, lookY = 0; // Mouse movement in counts.
        float deltaTime = 0;
        double time = 0; // Seconds, for the double press.
    };
    struct Settings {
        float walkSpeed = 4.3f, flySpeed = 10.9f, sprintMultiplier = 1.8f, verticalFlySpeed = 7.5f;
        float jumpSpeed = 8.2f, gravity = 28.0f, maxFallSpeed = 60.0f;
        float eyeHeight = 1.62f, height = 1.8f, radius = 0.3f;
        float lookSensitivity = 0.0025f; // Radians per mouse count.
        double doublePressSeconds = 0.3;
        bool groundPlane = true;     // An invisible floor at height 0, so an empty scene can be walked.
        bool landingEndsFlight = true; // Touching the ground while flying goes back to walking.
    };
    // Moves the body (feet position) by delta against the scene. Returns the share of delta that
    // was free (0 to 1) and the surface normal when something was hit; 1 means nothing was hit.
    using Sweep = std::function<float(const Vector3& feet, const Vector3& delta, Vector3& normal)>;

    void Reset(const Vector3& feet, float yaw, float pitch, bool flying);
    void Update(const Input& input, const Settings& settings, const Sweep& sweep = {});

    const Vector3& Feet() const { return feet_; }
    Vector3 Eye(const Settings& settings) const { return feet_ + Vector3{0, settings.eyeHeight, 0}; }
    // Where the eyes look (length 1). Yaw 0 looks along +Z, like the editor camera.
    Vector3 Forward() const;
    float Yaw() const { return yaw_; }
    float Pitch() const { return pitch_; }
    bool Flying() const { return flying_; }
    bool Grounded() const { return grounded_; }
    float VerticalSpeed() const { return verticalSpeed_; }
    // Editor camera values (orbit target/yaw/pitch at a short distance) that show exactly this view.
    void CameraState(const Settings& settings, float distance, Vector3& target, float& yaw, float& pitch) const;

  private:
    // Moves with sliding along what it hits. True when the downward part was stopped by a floor.
    bool Move(const Vector3& delta, const Sweep& sweep);
    Vector3 feet_{};
    float yaw_ = 0, pitch_ = 0, verticalSpeed_ = 0;
    bool flying_ = false, grounded_ = false;
    double lastJumpPress_ = -1000;
};
