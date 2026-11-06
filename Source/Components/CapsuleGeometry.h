#pragma once
#include "ColliderComponent.h"

// Normals point from the obstacle toward the capsule. Separation is signed.
namespace CapsuleGeometry {
using Capsule = ColliderComponent::WorldCapsule;
struct Contact {
    Vector3 normal{0, 1, 0}, point{};
    float separation = 0;
};
struct CastHit : Contact {
    float fraction = 1;
    bool startedOverlapping = false;
};
bool Valid(const Capsule& capsule);
ColliderComponent::WorldAabb Bounds(const Capsule& capsule, float margin = 0);
bool Distance(const Capsule& capsule, const ColliderComponent& obstacle, Contact& contact);
std::vector<Contact> Contacts(const Capsule& capsule, const ColliderComponent& obstacle,
                              float margin = 0);
bool Cast(const Capsule& capsule, const ColliderComponent& obstacle, const Vector3& displacement,
          float skin, CastHit& hit);
bool Raycast(const Capsule& capsule, const Vector3& origin, const Vector3& direction,
             float maximumDistance, float& distance, Vector3& normal);
} // namespace CapsuleGeometry
