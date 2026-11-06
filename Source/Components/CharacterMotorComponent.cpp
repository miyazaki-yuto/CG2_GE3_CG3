#include "CharacterMotorComponent.h"
#include "GameObject.h"
#include "Scene.h"
#include "RigidbodyComponent.h"
#include "PlayerCameraRig.h"
#include "ColliderComponent.h"
#include <algorithm>
#include <cmath>
namespace {
bool Finite(const Vector3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
Vector3 Approach(Vector3 from, Vector3 to, float amount) {
    auto d = to - from;
    const auto length = d.Length();
    return length <= amount || length < .000001f ? to : from + d * (amount / length);
}
} // namespace
bool CharacterMotorComponent::Usable() const {
    return GetOwner() && GetOwner()->GetScene() &&
           GetOwner()->GetScene()->IsRuntimeUpdateEnabled() && GetOwner()->IsActiveInHierarchy() &&
           IsEnabled();
}
void CharacterMotorComponent::Remap(const std::unordered_map<uint64_t, uint64_t>& ids) {
    if (ids.contains(referenceId))
        referenceId = ids.at(referenceId);
}
void CharacterMotorComponent::Start() {
    planeZ_ = GetOwner()->GetTransform().GetWorldPosition().z;
    facing_ = settings.plane == 0 ? Vector3{1, 0, 0} : Vector3{0, 0, 1};
}
void CharacterMotorComponent::OnDisable() {
    if (!Usable()) {
        supportId_ = 0;
        capsuleGrounded_ = previousGround_ = previousWall_ = previousCrushed_ = false;
        state_.grounded = state_.touchingWall = state_.touchingCeiling = state_.crushed = false;
        state_.groundObjectId = state_.wallObjectId = 0;
    }
    if (dashRemaining_ > 0 || dashRequested_)
        Emit("Character.DashEnded");
    input_ = {};
    baseVelocity_ = {};
    hasMove_ = false;
    sprintIntent_ = state_.sprinting = false;
    jumpRequested_ = dashRequested_ = false;
    jumpHeld_ = previousHeld_ = false;
    buffer_ = coyote_ = 0;
    dashRemaining_ = 0;
    cooldown_ = (std::min)(cooldown_, settings.dashCooldown);
    state_.dashing = false;
}
void CharacterMotorComponent::StopControlledMotion() {
    OnDisable();
    if (auto* body = GetOwner() ? GetOwner()->GetComponent<RigidbodyComponent>() : nullptr) {
        auto v = body->GetVelocity();
        if (settings.plane == 0 && !settings.horizontalOnly)
            v = external_;
        else {
            v.x = external_.x;
            v.z = settings.plane == 0 ? 0 : external_.z;
        }
        body->SetVelocity(v);
    }
}
void CharacterMotorComponent::SetControlsEnabled(bool enabled) {
    settings.controlsEnabled = enabled;
    if (!enabled)
        StopControlledMotion();
}
void CharacterMotorComponent::SetStateControlLock(const void* source, bool locked) {
    if (locked) {
        if (stateControlLocks_.insert(source).second) {
            StopControlledMotion();
            // Cancel ascent on entry to a locked state; falling/gravity still run.
            if (settings.horizontalOnly || settings.plane == 1)
                if (auto* body =
                        GetOwner() ? GetOwner()->GetComponent<RigidbodyComponent>() : nullptr) {
                    auto velocity = body->GetVelocity();
                    velocity.y = (std::min)(velocity.y, 0.f);
                    body->SetVelocity(velocity);
                }
        }
    } else
        stateControlLocks_.erase(source);
}
bool CharacterMotorComponent::SubmitMove(const Vector3& input, bool run, InputSource source) {
    if (!Usable() || !ControlsAllowed() || !Finite(input))
        return false;
    if (hasMove_ && source < source_)
        return true;
    input_ = input;
    running_ = run;
    hasMove_ = true;
    source_ = source;
    return true;
}
bool CharacterMotorComponent::RequestJump(bool held, InputSource source) {
    if (!Usable() || !ControlsAllowed() || !settings.jumpEnabled)
        return false;
    auto* body = GetOwner()->GetComponent<RigidbodyComponent>();
    if (!body || !body->IsEnabled() || body->GetBodyType() != RigidbodyComponent::BodyType::Dynamic)
        return false;
    jumpRequested_ = true;
    SetJumpHeld(held, source);
    return true;
}
bool CharacterMotorComponent::RequestDash() {
    if (!Usable() || !ControlsAllowed() || !settings.dashEnabled || dashRemaining_ > 0 ||
        dashRequested_ || cooldown_ > 0)
        return false;
    auto* b = GetOwner()->GetComponent<RigidbodyComponent>();
    if (!b || !b->IsEnabled() || b->GetBodyType() != RigidbodyComponent::BodyType::Dynamic)
        return false;
    if ((settings.jumpEnabled || settings.horizontalOnly || settings.plane == 1) &&
        !settings.airDash && !b->IsGrounded())
        return false;
    dashRequested_ = true;
    return true;
}
void CharacterMotorComponent::Emit(const char* event, float value) {
    if(graphDriven)return;
    std::string ignored;
    auto* o = GetOwner();
    if (o)
        o->GetScene()->QueueScriptEvent(o->GetId(), o->GetId(), event, value, ignored);
}
Vector3 CharacterMotorComponent::Direction(Vector3 v) const {
    // Normalize in double precision before rotation to handle all finite API inputs.
    if (settings.plane == 0) {
        v.z = 0;
        if (settings.horizontalOnly)
            v.y = 0;
    } else
        v.y = 0;
    const double length =
        std::sqrt(static_cast<double>(v.x) * v.x + static_cast<double>(v.y) * v.y +
                  static_cast<double>(v.z) * v.z);
    if (length > 1)
        v = {static_cast<float>(v.x / length), static_cast<float>(v.y / length),
             static_cast<float>(v.z / length)};
    if (settings.plane == 0) {
        v.z = 0;
        if (settings.horizontalOnly)
            v.y = 0;
    } else {
        v.y = 0;
        float yaw = 0;
        if (settings.reference != 0) {
            auto* o = GetOwner()->GetScene()->FindGameObject(referenceId);
            if (o) {
                const auto m = o->GetTransform().GetWorldMatrix();
                yaw = std::atan2(m.m[2][0], m.m[2][2]);
            } else if (settings.reference == 1) {
                if (const auto* rig = GetOwner()->GetComponent<PlayerCameraRig>())
                    yaw = rig->Yaw();
            } else {
                const auto m = GetOwner()->GetTransform().GetWorldMatrix();
                yaw = std::atan2(m.m[2][0], m.m[2][2]);
            }
        }
        v = {v.x * std::cos(yaw) + v.z * std::sin(yaw), 0,
             -v.x * std::sin(yaw) + v.z * std::cos(yaw)};
    }
    if (v.Length() > 1)
        v.Normalize();
    return v;
}
void CharacterMotorComponent::AddExternalVelocity(const Vector3& v) {
    if(graphDriven){if(Finite(v))if(auto* body=GetOwner()?GetOwner()->GetComponent<RigidbodyComponent>():nullptr)body->QueueGraphVelocityChange(v);return;}
    if (!Finite(v))
        return;
    external_.x += v.x;
    if (settings.plane == 0 && !settings.horizontalOnly)
        external_.y += v.y;
    if (settings.plane != 0)
        external_.z += v.z;
    if (auto* body = GetOwner() ? GetOwner()->GetComponent<RigidbodyComponent>() : nullptr) {
        auto delta = v;
        if (settings.plane == 0)
            delta.z = 0;
        body->SetVelocity(body->GetVelocity() + delta);
    }
}
void CharacterMotorComponent::ObserveAcceleration(const Vector3& a, float dt) {
    external_.x += a.x * dt;
    if (settings.plane == 0 && !settings.horizontalOnly)
        external_.y += a.y * dt;
    if (settings.plane != 0)
        external_.z += a.z * dt;
}
void CharacterMotorComponent::Step(float dt) {
    if(graphDriven)return;
    auto* body = GetOwner() ? GetOwner()->GetComponent<RigidbodyComponent>() : nullptr;
    if (!Usable() || !body || !body->IsEnabled() ||
        body->GetBodyType() != RigidbodyComponent::BodyType::Dynamic) {
        sprintIntent_ = state_.sprinting = false;
        return;
    }
    if (dt <= 0 || !std::isfinite(dt)) return;
    if (!settings.Validate(error_)) {
        OnDisable();
        return;
    }
    cooldown_ = (std::max)(0.f, cooldown_ - dt);
    const bool ground =
        body->IsGrounded() && (UsesCapsuleMovement() || body->GetVelocity().y <= .01f);
    if (ground) {
        coyote_ = settings.coyoteTime;
        extraUsed_ = 0;
        groundConsumed_ = false;
    } else
        coyote_ = (std::max)(0.f, coyote_ - dt);
    buffer_ = jumpRequested_ ? settings.jumpBuffer : (std::max)(0.f, buffer_ - dt);
    const bool jumpNow = jumpRequested_ || buffer_ > 0;
    auto move = Direction(ControlsAllowed() && hasMove_ ? input_ : Vector3{});
    if (move.Length() > .001f) {
        facing_ = move;
        facing_.Normalize();
    }
    const auto target = move * (settings.speed * (running_ ? settings.runMultiplier : 1));
    float rate = move.Length() > .001f ? settings.acceleration : settings.deceleration;
    const bool vertical = settings.jumpEnabled || settings.horizontalOnly || settings.plane == 1;
    if (vertical && !ground)
        rate *= settings.airControl;
    baseVelocity_ = rate == 0
                        ? (vertical && !ground && settings.airControl == 0 ? baseVelocity_ : target)
                        : Approach(baseVelocity_, target, rate * dt);
    external_ = external_ * std::exp(-settings.externalDrag * dt);
    auto velocity = baseVelocity_ + external_;
    if (vertical)
        velocity.y = body->GetVelocity().y;
    if (ControlsAllowed() && settings.jumpEnabled && jumpNow && dashRemaining_ <= 0 &&
        !dashRequested_) {
        const bool support = !groundConsumed_ && (ground || coyote_ > 0);
        if (support || extraUsed_ < settings.extraJumps) {
            if (!support)
                ++extraUsed_;
            groundConsumed_ = true;
            coyote_ = buffer_ = 0;
            velocity.y = settings.jumpSpeed;
            Emit("Character.Jumped", velocity.y);
        }
    }
    if (settings.variableJump && previousHeld_ && !jumpHeld_ && velocity.y > 0)
        velocity.y *= settings.jumpCut;
    bool startedDash = false;
    if (dashRequested_ && ControlsAllowed()) {
        dashDirection_ =
            settings.dashForward
                ? Direction(settings.plane == 0 ? Vector3{facing_.x < 0 ? -1.f : 1.f, 0, 0}
                                                : Vector3{0, 0, 1})
                : facing_;
        dashDirection_.Normalize();
        dashRemaining_ = settings.dashDuration;
        cooldown_ = (std::max)(0.f, settings.dashDuration + settings.dashCooldown - dt);
        startedDash = true;
        Emit("Character.DashStarted", settings.dashSpeed);
    }
    const bool dash = dashRemaining_ > 0;
    if (dash) {
        const float fraction = (std::min)(dt, dashRemaining_) / dt;
        const auto dashVelocity = dashDirection_ * settings.dashSpeed + external_;
        velocity.x = velocity.x * (1 - fraction) + dashVelocity.x * fraction;
        if (settings.plane == 0 && !vertical)
            velocity.y = velocity.y * (1 - fraction) + dashVelocity.y * fraction;
        else if (settings.plane == 1)
            velocity.z = velocity.z * (1 - fraction) + dashVelocity.z * fraction;
        dashRemaining_ = (std::max)(0.f, dashRemaining_ - dt);
        if (dashRemaining_ == 0)
            Emit("Character.DashEnded");
    }
    if (vertical && body->UsesGravity()) {
        const float multiplier = dash && !settings.dashGravity ? 0
                                 : velocity.y > 0              ? settings.riseGravity
                                                               : settings.fallGravity;
        velocity.y += RigidbodyComponent::kGravity.y * (multiplier - 1) * dt;
    }
    if (dash && !UsesCapsuleMovement()) {
        auto movement = velocity;
        if (vertical)
            movement.y = 0;
        if (settings.plane == 0)
            movement.z = 0;
        const float distance = movement.Length() * dt;
        if (distance > .0001f)
            if (auto* collider = GetOwner()->GetComponent<ColliderComponent>();
                collider && collider->IsEnabled()) {
                const auto box = collider->GetWorldAabb();
                const auto center = (box.minimum + box.maximum) * .5f,
                           extent = (box.maximum - box.minimum) * .5f;
                const auto direction = movement * (1 / movement.Length());
                const float leading = std::abs(direction.x) * extent.x +
                                      std::abs(direction.y) * extent.y +
                                      std::abs(direction.z) * extent.z;
                const Vector3 side = settings.plane == 0 ? Vector3{-direction.y, direction.x, 0}
                                                         : Vector3{direction.z, 0, -direction.x};
                const float width = std::abs(side.x) * extent.x + std::abs(side.y) * extent.y +
                                    std::abs(side.z) * extent.z;
                float allowed = distance;
                for (int v = -1; v <= 1; ++v)
                    for (int u = -1; u <= 1; ++u) {
                        const auto offset =
                            side * (static_cast<float>(u) * width * .9f) +
                            (settings.plane == 1
                                 ? Vector3{0, static_cast<float>(v) * extent.y * .9f, 0}
                                 : Vector3{});
                        Scene::RaycastHit hit;
                        if (GetOwner()->GetScene()->Raycast(center + offset, direction,
                                                            distance + leading, hit, 0xFFFFFFFFu,
                                                            false, GetOwner()->GetId()))
                            allowed =
                                (std::min)(allowed, (std::max)(0.f, hit.distance - leading - .01f));
                    }
                if (allowed < distance) {
                    const float ratio = allowed / distance;
                    velocity.x *= ratio;
                    if (settings.plane == 0 && !vertical)
                        velocity.y *= ratio;
                    if (settings.plane == 1)
                        velocity.z *= ratio;
                    if (dashRemaining_ > 0)
                        Emit("Character.DashEnded");
                    dashRemaining_ = 0;
                    cooldown_ = settings.dashCooldown;
                }
            }
    }
    if (settings.plane == 0) {
        velocity.z = 0;
        auto p = GetOwner()->GetTransform().GetWorldPosition();
        p.z = planeZ_;
        GetOwner()->GetTransform().SetWorldPosition(p);
    }
    body->SetVelocity(velocity);
    state_.dashing = dash && (dashRemaining_ > 0 || startedDash);
    state_.cooldown = cooldown_;
    sprintIntent_ = ControlsAllowed() && hasMove_ && running_ && input_.Length() > .05f && !state_.dashing;
    jumpRequested_ = dashRequested_ = false;
    previousHeld_ = jumpHeld_;
    hasMove_ = false;
    running_ = false;
    source_ = heldSource_ = InputSource::Automatic;
}
void CharacterMotorComponent::PostPhysics() {
    auto* body = GetOwner() ? GetOwner()->GetComponent<RigidbodyComponent>() : nullptr;
    if (!Usable() || !body || !body->IsEnabled() ||
        body->GetBodyType() != RigidbodyComponent::BodyType::Dynamic) {
        sprintIntent_ = state_.sprinting = false;
        return;
    }
    const auto v = body->GetVelocity();
    if(graphDriven){state_.grounded=body->IsGrounded();state_.velocity=v;return;}
    const bool ground = body->IsGrounded() && (UsesCapsuleMovement() || v.y <= .01f);
    if (ground && !state_.grounded && settings.jumpEnabled)
        Emit("Character.Landed", std::abs(state_.velocity.y));
    state_.grounded = ground;
    state_.velocity = v;
    auto horizontal = v;
    if (settings.jumpEnabled || settings.horizontalOnly || settings.plane == 1)
        horizontal.y = 0;
    state_.speed = horizontal.Length();
    const bool moving = state_.speed > .05f;
    if (moving != state_.moving)
        Emit(moving ? "Character.MoveStarted" : "Character.MoveStopped", state_.speed);
    state_.moving = moving;
    state_.sprinting = sprintIntent_ && moving && !state_.dashing && ControlsAllowed();
    if (dashRemaining_ > 0 &&
        Vector3::Dot(horizontal, dashDirection_) < settings.dashSpeed * .15f) {
        dashRemaining_ = 0;
        state_.dashing = false;
        Emit("Character.DashEnded");
    }
    if (dashRemaining_ <= 0)
        state_.dashing = false;
    if (settings.plane == 0 && !settings.horizontalOnly && std::abs(v.y) < .001f)
        external_.y = 0;
    if (std::abs(v.x) < .001f)
        external_.x = 0;
    if (std::abs(v.z) < .001f)
        external_.z = 0;
    if (settings.plane == 0) {
        auto p = GetOwner()->GetTransform().GetWorldPosition();
        p.z = planeZ_;
        GetOwner()->GetTransform().SetWorldPosition(p);
    }
}
