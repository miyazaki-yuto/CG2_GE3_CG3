#include "MapWalker.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr float kPitchLimit = 1.55f; // Just short of straight up and down.
}

void MapWalker::Reset(const Vector3& feet, float yaw, float pitch, bool flying) {
    feet_ = feet;
    yaw_ = yaw;
    pitch_ = std::clamp(pitch, -kPitchLimit, kPitchLimit);
    flying_ = flying;
    grounded_ = false;
    verticalSpeed_ = 0;
    lastJumpPress_ = -1000;
}

Vector3 MapWalker::Forward() const {
    const float horizontal = std::cos(pitch_);
    return {std::sin(yaw_) * horizontal, std::sin(pitch_), std::cos(yaw_) * horizontal};
}

void MapWalker::CameraState(const Settings& settings, float distance, Vector3& target, float& yaw, float& pitch) const {
    // The editor camera sits at target + distance * (sin(yaw)cos(pitch), sin(pitch), -cos(yaw)cos(pitch))
    // and looks at target; choosing these makes it sit at the eyes and look forward.
    const Vector3 forward = Forward();
    target = Eye(settings) + forward * distance;
    yaw = std::atan2(-forward.x, forward.z);
    pitch = std::asin(std::clamp(-forward.y, -1.0f, 1.0f));
}

bool MapWalker::Move(const Vector3& delta, const Sweep& sweep) {
    if (!sweep) {
        feet_ = feet_ + delta;
        return false;
    }
    bool landed = false;
    Vector3 remaining = delta;
    // A few passes slide along walls and floors instead of stopping dead at the first touch.
    for (int pass = 0; pass < 3 && remaining.Length() > 1e-5f; ++pass) {
        Vector3 normal{};
        const float free = std::clamp(sweep(feet_, remaining, normal), 0.0f, 1.0f);
        feet_ = feet_ + remaining * free;
        if (free >= 1.0f) break;
        if (normal.y > 0.6f && remaining.y < 0) landed = true;
        remaining = remaining * (1.0f - free);
        // Keep only the part that runs along the surface.
        const float into = Vector3::Dot(remaining, normal);
        if (into < 0) remaining = remaining - normal * into;
    }
    return landed;
}

void MapWalker::Update(const Input& input, const Settings& settings, const Sweep& sweep) {
    const float dt = std::clamp(input.deltaTime, 0.0f, 0.1f); // A long hitch must not throw the body.
    yaw_ += input.lookX * settings.lookSensitivity;
    pitch_ = std::clamp(pitch_ - input.lookY * settings.lookSensitivity, -kPitchLimit, kPitchLimit);

    // Space twice in a short time switches flying; the first press still jumps, as in Minecraft.
    if (input.jumpPressed) {
        if (input.time - lastJumpPress_ <= settings.doublePressSeconds) {
            flying_ = !flying_;
            verticalSpeed_ = 0;
            lastJumpPress_ = -1000; // A third press starts a new pair.
        } else {
            lastJumpPress_ = input.time;
            if (!flying_ && grounded_) verticalSpeed_ = settings.jumpSpeed;
        }
    }

    // Movement on the ground plane, relative to where the eyes point.
    const Vector3 ahead{std::sin(yaw_), 0, std::cos(yaw_)};
    const Vector3 side{std::cos(yaw_), 0, -std::sin(yaw_)};
    Vector3 wish{};
    if (input.forward) wish = wish + ahead;
    if (input.back) wish = wish - ahead;
    if (input.right) wish = wish + side;
    if (input.left) wish = wish - side;
    if (wish.Length() > 1e-5f) wish.Normalize();
    const float speed = (flying_ ? settings.flySpeed : settings.walkSpeed) * (input.sprint ? settings.sprintMultiplier : 1.0f);
    Move(wish * (speed * dt), sweep);

    if (flying_) {
        const float rise = (input.jumpHeld ? 1.0f : 0.0f) - (input.descend ? 1.0f : 0.0f);
        verticalSpeed_ = rise * settings.verticalFlySpeed * (input.sprint ? settings.sprintMultiplier : 1.0f);
    } else {
        verticalSpeed_ = (std::max)(verticalSpeed_ - settings.gravity * dt, -settings.maxFallSpeed);
    }
    const bool landed = Move({0, verticalSpeed_ * dt, 0}, sweep);
    grounded_ = landed;
    if (settings.groundPlane && feet_.y <= 0.0f && verticalSpeed_ <= 0.0f) {
        feet_.y = 0.0f;
        grounded_ = true;
    }
    if (grounded_ && verticalSpeed_ < 0) {
        verticalSpeed_ = 0;
        if (flying_ && settings.landingEndsFlight) flying_ = false;
    }
    // Hitting a ceiling stops the rise.
    if (!grounded_ && verticalSpeed_ > 0 && !flying_ && sweep) {
        Vector3 normal{};
        if (sweep(feet_, {0, 0.01f, 0}, normal) < 1.0f && normal.y < -0.6f) verticalSpeed_ = 0;
    }
}
