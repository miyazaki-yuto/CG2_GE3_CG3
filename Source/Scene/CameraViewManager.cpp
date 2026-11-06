#include "CameraViewManager.h"
#include "Scene.h"
#include "CameraComponent.h"
#include <algorithm>
bool CameraViewManager::Acquire(Scene& scene, uint64_t owner, uint64_t camera) {
    auto* object = scene.FindGameObject(camera);
    if (!owner || !object || !object->GetComponent<CameraComponent>())
        return false;
    if (!claims_.empty() && claims_.back().owner == owner && claims_.back().camera == camera)
        return true;
    if (claims_.empty()) {
        original_.clear();
        for (const auto& o : scene.GetGameObjects())
            if (auto* c = o->GetComponent<CameraComponent>();
                c && c->IsEnabled() && o->GetId() != camera)
                original_.push_back(o->GetId());
    }
    std::erase_if(claims_, [&](const auto& c) { return c.owner == owner; });
    std::erase(original_, camera);
    claims_.push_back({owner, camera});
    Apply(scene);
    return true;
}
void CameraViewManager::Apply(Scene& scene) {
    for (const auto& o : scene.GetGameObjects())
        if (auto* c = o->GetComponent<CameraComponent>()) {
            const bool active = claims_.empty() ? std::find(original_.begin(), original_.end(),
                                                            o->GetId()) != original_.end()
                                                : o->GetId() == claims_.back().camera;
            c->SetEnabled(active);
        }
}
void CameraViewManager::Release(Scene& scene, uint64_t owner) {
    const auto count = claims_.size();
    std::erase_if(claims_, [&](const auto& c) { return c.owner == owner; });
    if (count != claims_.size()) {
        Apply(scene);
        if (claims_.empty())
            original_.clear();
    }
}
