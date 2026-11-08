#include "MapScene.h"

#include "ColliderComponent.h"
#include "GameObject.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "PrefabInstanceComponent.h"
#include "Scene.h"

#include <algorithm>
#include <limits>
#include <vector>

namespace {
MapPlacement::Box Empty() {
    constexpr float big = (std::numeric_limits<float>::max)();
    return {{big, big, big}, {-big, -big, -big}};
}
void Grow(MapPlacement::Box& box, const Vector3& point) {
    box.min = {(std::min)(box.min.x, point.x), (std::min)(box.min.y, point.y), (std::min)(box.min.z, point.z)};
    box.max = {(std::max)(box.max.x, point.x), (std::max)(box.max.y, point.y), (std::max)(box.max.z, point.z)};
}
// Every model's box corners, through the given matrix applied after each part's world matrix.
bool Collect(const GameObject& object, const Matrix4x4& into, MapPlacement::Box& box) {
    bool any = false;
    std::vector<const GameObject*> open{&object};
    while (!open.empty()) {
        const GameObject* current = open.back();
        open.pop_back();
        for (const auto* child : current->GetChildren()) open.push_back(child);
        const auto* renderer = current->GetComponent<ModelRendererComponent>();
        const Model* model = renderer != nullptr ? renderer->GetModel() : nullptr;
        if (model == nullptr || !model->HasBounds() || model->IsSkySphere()) continue;
        const Matrix4x4 world = Multiply(current->GetTransform().GetWorldMatrix(), into);
        const auto& lo = model->GetBoundsMin();
        const auto& hi = model->GetBoundsMax();
        for (int corner = 0; corner < 8; ++corner) {
            Grow(box, Transform({corner & 1 ? hi.x : lo.x, corner & 2 ? hi.y : lo.y, corner & 4 ? hi.z : lo.z}, world));
        }
        any = true;
    }
    return any;
}
GameObject* FindChild(GameObject* parent, const std::string& name, const char* tag) {
    for (auto* child : parent->GetChildren()) {
        if (!child->IsPendingDestroy() && child->GetTag() == tag && child->GetName() == name) return child;
    }
    return nullptr;
}
} // namespace

GameObject& MapScene::Root(Scene& scene) {
    for (const auto& object : scene.GetGameObjects()) {
        if (!object->IsPendingDestroy() && object->GetParent() == nullptr && object->GetTag() == kRootTag) return *object;
    }
    auto& root = scene.CreateGameObject("Map");
    root.SetTag(kRootTag);
    return root;
}

GameObject& MapScene::Category(Scene& scene, const std::string& name) {
    auto& root = Root(scene);
    const std::string label = name.empty() ? "その他" : name;
    if (auto* found = FindChild(&root, label, kCategoryTag)) return *found;
    auto& category = scene.CreateGameObject(label);
    category.SetTag(kCategoryTag);
    category.SetParent(&root, false);
    return category;
}

bool MapScene::IsContainer(const GameObject& object) {
    return object.GetTag() == kRootTag || object.GetTag() == kCategoryTag;
}

GameObject* MapScene::InstanceOf(GameObject& part) {
    for (GameObject* current = &part; current != nullptr; current = current->GetParent()) {
        const GameObject* parent = current->GetParent();
        if (parent != nullptr && parent->GetTag() == kCategoryTag) return current;
    }
    return &part;
}

std::string MapScene::AssetOf(const GameObject& object) {
    if (const auto* prefab = object.GetComponent<PrefabInstanceComponent>(); prefab != nullptr && !prefab->GetPrefabGuid().empty()) {
        return prefab->GetPrefabGuid();
    }
    std::vector<const GameObject*> open{&object};
    while (!open.empty()) {
        const GameObject* current = open.back();
        open.pop_back();
        if (const auto* renderer = current->GetComponent<ModelRendererComponent>(); renderer != nullptr && !renderer->GetModelGuid().empty()) {
            return renderer->GetModelGuid();
        }
        for (const auto* child : current->GetChildren()) open.push_back(child);
    }
    return {};
}

bool MapScene::LocalBounds(const GameObject& object, MapPlacement::Box& bounds) {
    auto box = Empty();
    if (!Collect(object, Inverse(object.GetTransform().GetWorldMatrix()), box)) return false;
    bounds = box;
    return true;
}

bool MapScene::WorldBounds(const GameObject& object, MapPlacement::Box& bounds) {
    auto box = Empty();
    if (!Collect(object, MakeIdentity4x4(), box)) return false;
    bounds = box;
    return true;
}

bool MapScene::LooksLikeGround(const MapPlacement::Box& local) {
    const Vector3 size = local.Size();
    const float footprint = (std::min)(size.x, size.z);
    return footprint >= 4.0f && size.y <= footprint * 0.2f;
}

bool MapScene::FitCollider(GameObject& object, const MapPlacement::Box& local, PrimitiveDrawer* drawer, int debugTexture,
                           bool useShape) {
    std::vector<const GameObject*> open{&object};
    while (!open.empty()) {
        const GameObject* current = open.back();
        open.pop_back();
        if (current->GetComponent<ColliderComponent>() != nullptr) return false; // It brought its own.
        for (const auto* child : current->GetChildren()) open.push_back(child);
    }
    if (useShape) {
        const auto* renderer = object.GetComponent<ModelRendererComponent>();
        const Model* model = renderer != nullptr ? renderer->GetModel() : nullptr;
        if (model != nullptr) {
            const auto& points = model->GetRayTracingTriangles();
            std::vector<ColliderComponent::Triangle> triangles;
            triangles.reserve(points.size() / 3);
            for (size_t i = 0; i + 2 < points.size(); i += 3) {
                ColliderComponent::Triangle triangle{points[i], points[i + 1], points[i + 2]};
                if (Cross(triangle[1] - triangle[0], triangle[2] - triangle[0]).Length() >= 1e-8f) triangles.push_back(triangle);
            }
            // Very heavy meshes stay boxes: the triangles are written into the scene file.
            if (!triangles.empty() && triangles.size() <= 50000) {
                auto* mesh = object.AddComponent<ColliderComponent>(drawer, debugTexture, ColliderComponent::ColliderType::Mesh);
                std::string error;
                if (mesh->SetMeshTriangles(std::move(triangles), error)) {
                    mesh->SetDebugDrawEnabled(false);
                    return true;
                }
                object.RemoveComponent(mesh);
            }
        }
    }
    auto* collider = object.AddComponent<ColliderComponent>(drawer, debugTexture, ColliderComponent::ColliderType::Obb);
    collider->SetCenterOffset(local.Center());
    const Vector3 size = local.Size();
    collider->SetHalfExtents({(std::max)(size.x * 0.5f, 0.01f), (std::max)(size.y * 0.5f, 0.01f), (std::max)(size.z * 0.5f, 0.01f)});
    collider->SetDebugDrawEnabled(false);
    return true;
}
