#include "Scene.h"
#include <algorithm>
#include <cmath>
namespace {
bool Eligible(const GameObject& o, uint32_t mask, bool triggers, GameObject::Id ignore,
              GameObject::Id support = 0) {
    if (o.GetId() == ignore || o.GetId() == support || !o.IsActiveInHierarchy() ||
        o.IsPendingDestroy() || o.GetLayer() < 0 || o.GetLayer() > 31 ||
        (mask & (1u << o.GetLayer())) == 0)
        return false;
    for (auto* parent = o.GetParent(); parent; parent = parent->GetParent())
        if (parent->GetId() == ignore || parent->GetId() == support)
            return false;
    (void)triggers;
    return true;
}
bool Usable(const ColliderComponent& c, bool triggers) {
    return c.IsEnabled() && (triggers || !c.IsTrigger());
}
bool Overlaps(const ColliderComponent::WorldAabb& a, const ColliderComponent::WorldAabb& b) {
    return a.minimum.x <= b.maximum.x && a.maximum.x >= b.minimum.x && a.minimum.y <= b.maximum.y &&
           a.maximum.y >= b.minimum.y && a.minimum.z <= b.maximum.z && a.maximum.z >= b.minimum.z;
}
} // namespace
bool Scene::CapsuleCast(const ColliderComponent::WorldCapsule& capsule, const Vector3& displacement,
                        CapsuleHit& hit, float skin, uint32_t mask, bool triggers,
                        GameObject::Id ignore, GameObject::Id support) const {
    hit = {};
    if (!CapsuleGeometry::Valid(capsule) || !std::isfinite(skin) || skin < 0 ||
        !std::isfinite(displacement.x) || !std::isfinite(displacement.y) ||
        !std::isfinite(displacement.z) || !std::isfinite(displacement.Length()))
        return false;
    auto bounds = CapsuleGeometry::Bounds(capsule, skin);
    auto end = capsule;
    end.a = end.a + displacement;
    end.b = end.b + displacement;
    const auto b = CapsuleGeometry::Bounds(end, skin);
    bounds.minimum = {(std::min)(bounds.minimum.x, b.minimum.x),
                      (std::min)(bounds.minimum.y, b.minimum.y),
                      (std::min)(bounds.minimum.z, b.minimum.z)};
    bounds.maximum = {(std::max)(bounds.maximum.x, b.maximum.x),
                      (std::max)(bounds.maximum.y, b.maximum.y),
                      (std::max)(bounds.maximum.z, b.maximum.z)};
    float nearest = 1;
    bool found = false;
    for (const auto& o : gameObjects_) {
        if (!Eligible(*o, mask, triggers, ignore, support))
            continue;
        for (const auto& component : o->GetComponents()) {
            auto* collider = dynamic_cast<ColliderComponent*>(component.get());
            if (!collider || !Usable(*collider, triggers) || !Overlaps(bounds, collider->GetWorldAabb()))
                continue;
            CapsuleGeometry::CastHit candidate;
            if (!CapsuleGeometry::Cast(capsule, *collider, displacement, skin, candidate) ||
                (found && candidate.fraction >= nearest))
                continue;
            found = true;
            nearest = candidate.fraction;
            hit.object = o.get();
            hit.point = candidate.point;
            hit.normal = candidate.normal;
            hit.distance = nearest * displacement.Length();
            hit.startedOverlapping = candidate.startedOverlapping;
            hit.penetration = (std::max)(0.f, -candidate.separation);
        }
    }
    return found;
}
std::vector<Scene::CapsuleOverlap> Scene::OverlapCapsule(
    const ColliderComponent::WorldCapsule& capsule, float margin, uint32_t mask, bool triggers,
    GameObject::Id ignore) const {
    std::vector<CapsuleOverlap> hits;
    if (!CapsuleGeometry::Valid(capsule) || !std::isfinite(margin) || margin < 0)
        return hits;
    const auto bounds = CapsuleGeometry::Bounds(capsule, margin);
    for (const auto& o : gameObjects_) {
        if (!Eligible(*o, mask, triggers, ignore))
            continue;
        for (const auto& component : o->GetComponents()) {
            auto* collider = dynamic_cast<ColliderComponent*>(component.get());
            if (!collider || !Usable(*collider, triggers) || !Overlaps(bounds, collider->GetWorldAabb()))
                continue;
            for (const auto& contact : CapsuleGeometry::Contacts(capsule, *collider, margin))
                hits.push_back({o.get(), contact});
        }
    }
    return hits;
}
