#include "CharacterMotorComponent.h"
#include "ColliderComponent.h"
#include "GameObject.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include <algorithm>
#include <cmath>

bool CharacterMotorComponent::UsesCapsuleMovement() const {
    auto* o = GetOwner();
    auto* c = o ? o->GetComponent<ColliderComponent>() : nullptr;
    auto* b = o ? o->GetComponent<RigidbodyComponent>() : nullptr;
    return IsEnabled() && settings.collisionMovement && c && c->IsEnabled() && !c->IsTrigger() &&
           c->GetColliderType() == ColliderComponent::ColliderType::Capsule && b &&
           b->IsEnabled() && b->GetBodyType() == RigidbodyComponent::BodyType::Dynamic;
}
bool CharacterMotorComponent::MoveCharacter(const Vector3& velocity, float dt) {
    if (!Usable() || !UsesCapsuleMovement() || dt <= 0 || !std::isfinite(dt))
        return false;
    auto* owner = GetOwner();
    auto* scene = owner->GetScene();
    auto* collider = owner->GetComponent<ColliderComponent>();
    auto* body = owner->GetComponent<RigidbodyComponent>();
    const bool vertical = settings.jumpEnabled || settings.horizontalOnly || settings.plane == 1;
    const bool wasGrounded = vertical && state_.grounded;
    const bool jumping = velocity.y > .1f;
    const float skin = settings.skinWidth,
                cosSlope = std::cos(settings.slopeLimit * .017453292519943295f);
    auto& transform = owner->GetTransform();
    Vector3 position = transform.GetWorldPosition();
    const auto originalCapsule = collider->GetWorldCapsule();
    const auto originalPosition = position;
    const auto capsule = [&](Vector3 p) {
        auto c = originalCapsule;
        const auto offset = p - originalPosition;
        c.a = c.a + offset;
        c.b = c.b + offset;
        return c;
    };
    const auto cast = [&](Vector3 p, Vector3 move, Scene::CapsuleHit& hit, uint64_t support = 0) {
        return scene->CapsuleCast(capsule(p), move, hit, skin, 0xFFFFFFFFu, false, owner->GetId(),
                                  support);
    };
    state_.touchingWall = state_.touchingCeiling = state_.crushed = false;
    state_.wallNormal = {};
    state_.wallObjectId = 0;
    const auto classify = [&](const Scene::CapsuleHit& hit) {
        if (hit.normal.y < -.5f)
            state_.touchingCeiling = true;
        else if (hit.normal.y < cosSlope) {
            state_.touchingWall = true;
            state_.wallNormal = hit.normal;
            state_.wallObjectId = hit.object ? hit.object->GetId() : 0;
        }
    };
    // Carry the contact point in the platform's local coordinates, including rotation.
    if (wasGrounded && !jumping && settings.followMovingGround && supportId_) {
        auto* support = scene->FindGameObject(supportId_);
        if (support && support->IsActiveInHierarchy() && !support->IsPendingDestroy()) {
            bool solid = false;
            for (const auto& component : support->GetComponents())
                if (auto* c = dynamic_cast<ColliderComponent*>(component.get()); c && c->IsEnabled() && !c->IsTrigger())
                    solid = true;
            if (solid) {
                const auto point =
                    Transform(supportLocalPoint_, support->GetTransform().GetWorldMatrix());
                const auto carry = point - supportWorldPoint_;
                Scene::CapsuleHit hit;
                if (carry.Length() > .000001f) {
                    if (cast(position, carry, hit, supportId_)) {
                        position =
                            position + carry * (std::max)(0.f, hit.distance / carry.Length());
                        classify(hit);
                    } else
                        position = position + carry;
                }
            }
        }
    }
    // Resolve all nearby contact normals instead of keeping just the deepest mesh triangle.
    for (int iteration = 0; iteration < 12; ++iteration) {
        const auto overlaps =
            scene->OverlapCapsule(capsule(position), skin, 0xFFFFFFFFu, false, owner->GetId());
        bool corrected = false;
        for (const auto& overlap : overlaps) {
            const auto& c = overlap.contact;
            if (c.separation < skin - .0001f) {
                position = position + c.normal * (std::min)(2.f, skin - c.separation + .0001f);
                corrected = true;
            }
        }
        if (!corrected)
            break;
    }
    Vector3 movement = velocity * dt;
    if (wasGrounded && !jumping && state_.groundNormal.y >= cosSlope) {
        movement.y = -(movement.x * state_.groundNormal.x + movement.z * state_.groundNormal.z) /
                     state_.groundNormal.y;
    }
    const auto beforeMovement = position;
    Vector3 remaining = movement;
    for (int iteration = 0; iteration < 8 && remaining.Length() > .000001f; ++iteration) {
        Scene::CapsuleHit hit;
        if (!cast(position, remaining, hit)) {
            position = position + remaining;
            break;
        }
        const float fraction = (std::clamp)(hit.distance / remaining.Length(), 0.f, 1.f);
        const auto contactPosition = position + remaining * fraction;
        classify(hit);
        // A step is a complete up/forward/down trial. Failed trials change no state.
        if (wasGrounded && !jumping && hit.normal.y < cosSlope && hit.normal.y > -.1f &&
            settings.stepHeight > 0 && (!state_.dashing || settings.stepDuringDash)) {
            const Vector3 up{0, settings.stepHeight, 0}, forward{remaining.x, 0, remaining.z};
            Scene::CapsuleHit overhead, front, ground;
            if (forward.Length() > .00001f && !cast(position, up, overhead) &&
                !cast(position + up, forward, front) &&
                cast(position + up + forward, {0, -settings.stepHeight - settings.groundProbe, 0},
                     ground) &&
                ground.normal.y >= cosSlope && !ground.startedOverlapping) {
                const auto landed = position + up + forward + Vector3{0, -ground.distance, 0};
                if (landed.y - position.y <= settings.stepHeight + .001f &&
                    landed.y - position.y >= -settings.groundProbe) {
                    position = landed;
                    remaining = {};
                    break;
                }
            }
        }
        position = contactPosition;
        remaining = remaining * (1 - fraction);
        const float into = Vector3::Dot(remaining, hit.normal);
        if (into < 0)
            remaining = remaining - hit.normal * into;
        if (hit.normal.y > 0 && hit.normal.y < cosSlope && !jumping) {
            remaining.y = (std::min)(remaining.y, 0.f);
            if (!settings.slideOnSteepSlope && velocity.y <= 0)
                remaining = {};
        }
        if (hit.startedOverlapping && fraction == 0)
            break;
    }
    auto solvedVelocity = (position - beforeMovement) / dt;
    capsuleGrounded_ = false;
    state_.groundObjectId = 0;
    state_.groundNormal = {0, 1, 0};
    state_.slopeAngle = 0;
    supportId_ = 0;
    if (vertical && !jumping) {
        Scene::CapsuleHit ground;
        const float probe = wasGrounded ? (std::max)(settings.groundProbe, settings.groundSnap)
                                        : settings.groundProbe;
        if (cast(position, {0, -probe, 0}, ground) && !ground.startedOverlapping &&
            ground.normal.y >= cosSlope) {
            position.y -= ground.distance;
            capsuleGrounded_ = true;
            state_.groundObjectId = ground.object->GetId();
            state_.groundNormal = ground.normal;
            state_.slopeAngle = std::acos((std::clamp)(ground.normal.y, -1.f, 1.f)) * 57.295779513f;
            solvedVelocity.y = 0;
            supportId_ = ground.object->GetId();
            supportWorldPoint_ = position;
            supportLocalPoint_ =
                Transform(position, Inverse(ground.object->GetTransform().GetWorldMatrix()));
        }
    }
    if (state_.touchingCeiling)
        solvedVelocity.y = (std::min)(solvedVelocity.y, 0.f);
    // A trapped character stops; the game can react through the crushed event/state.
    for (const auto& overlap :
         scene->OverlapCapsule(capsule(position), 0, 0xFFFFFFFFu, false, owner->GetId()))
        if (overlap.contact.separation < -.005f) {
            state_.crushed = true;
            solvedVelocity = {};
            break;
        }
    if (settings.plane == 0) {
        position.z = planeZ_;
        solvedVelocity.z = 0;
    }
    transform.SetWorldPosition(position);
    body->SetVelocity(solvedVelocity);
    body->SetGrounded(capsuleGrounded_);
    if (!graphDriven && previousGround_ && !capsuleGrounded_)
        Emit("Character.LeftGround");
    if (state_.touchingWall && !previousWall_)
        Emit("Character.HitWall");
    if (state_.crushed && !previousCrushed_)
        Emit("Character.Crushed");
    previousGround_ = capsuleGrounded_;
    previousWall_ = state_.touchingWall;
    previousCrushed_ = state_.crushed;
    return true;
}
