#pragma once

#include "CommonTypes.h"
#include "RendererComponent.h"

#include <array>
#include <vector>
#include <string>

class PrimitiveDrawer;

// Sphere／AABB／OBBをGameObjectのTransformに追従させる当たり判定Component。
// Sceneがペアを検査し、Component::OnCollisionEnter/Stay/Exitを呼び出す。
class ColliderComponent final : public RendererComponent {
public:
    enum class ColliderType {
        Sphere,
        Aabb,
        Obb,
        Mesh,
        Capsule
    };

    struct WorldSphere {
        Vector3 center{};
        float radius = 0.5f;
    };

    struct WorldCapsule {
        Vector3 a{0, -.55f, 0}, b{0, .55f, 0};
        float radius = .35f;
    };

    struct WorldBox {
        Vector3 center{};
        std::array<Vector3, 3> axes{
            Vector3{ 1.0f, 0.0f, 0.0f },
            Vector3{ 0.0f, 1.0f, 0.0f },
            Vector3{ 0.0f, 0.0f, 1.0f }
        };
        Vector3 halfExtents{ 0.5f, 0.5f, 0.5f };
    };

    struct WorldAabb {
        Vector3 minimum{};
        Vector3 maximum{};
    };

    // normalはleftからrightへ向き、penetrationは重なり量を表す。
    struct Contact {
        Vector3 normal{ 0.0f, 1.0f, 0.0f };
        float penetration = 0.0f;
    };

    ColliderComponent(
        PrimitiveDrawer* primitiveDrawer,
        int debugTextureHandle,
        ColliderType colliderType = ColliderType::Sphere);
    ~ColliderComponent() override = default;

    ColliderComponent(const ColliderComponent&) = delete;
    ColliderComponent& operator=(const ColliderComponent&) = delete;

    void Render() override;

    ColliderType GetColliderType() const { return colliderType_; }
    void SetColliderType(ColliderType colliderType) {
        colliderType_ = colliderType;
    }
    const Vector3& GetCenterOffset() const { return centerOffset_; }
    void SetCenterOffset(const Vector3& offset) { centerOffset_ = offset; }
    float GetRadius() const { return radius_; }
    void SetRadius(float radius);
    const Vector3& GetHalfExtents() const { return halfExtents_; }
    void SetHalfExtents(const Vector3& halfExtents);
    using Triangle = std::array<Vector3, 3>;
    float GetHeight() const {
        return height_;
    }
    void SetHeight(float height);
    WorldCapsule GetWorldCapsule() const;
    void QueryMeshTriangles(const WorldAabb& bounds, std::vector<Triangle>& triangles) const;
    // Static, model-local triangle surface. Data is baked once and saved with the scene/Prefab.
    bool SetMeshTriangles(std::vector<Triangle> triangles, std::string& error);
    bool LoadStaticMesh(const std::string& filePath, std::string& error);
    const std::vector<Triangle>& GetMeshTriangles() const {
        return meshTriangles_;
    }
    // Tells an object's colliders apart, such as "Body" and "Hitbox". May be empty.
    const std::string& GetColliderName() const { return colliderName_; }
    void SetColliderName(const std::string& name) { colliderName_ = name; }
    // Unique while the program runs. Not saved.
    uint64_t GetRuntimeId() const { return runtimeId_; }
    bool IsTrigger() const { return isTrigger_; }
    void SetTrigger(bool trigger) { isTrigger_ = trigger; }
    bool IsDebugDrawEnabled() const { return debugDrawEnabled_; }
    void SetDebugDrawEnabled(bool enabled) { debugDrawEnabled_ = enabled; }
    bool IsColliding() const { return isColliding_; }
    void SetColliding(bool colliding) { isColliding_ = colliding; }

    bool Raycast(const Vector3& origin, const Vector3& unitDirection, float maxDistance, float& distance, Vector3& normal) const;
    WorldSphere GetWorldSphere() const;
    WorldBox GetWorldBox() const;
    WorldAabb GetWorldAabb() const;
    static bool ComputeContact(
        const ColliderComponent& left,
        const ColliderComponent& right,
        Contact& contact);
    static bool Intersects(
        const ColliderComponent& left,
        const ColliderComponent& right);

private:
    void DrawDebugBox(const WorldBox& box, const Vector4& color);

    Triangle WorldTriangle(const Triangle& triangle, const Matrix4x4& world) const;
    bool ComputeMeshContact(const ColliderComponent& other, Contact& contact) const;
    void DrawDebugCapsule(const Vector4& color);
    void BuildMeshTree();
    struct MeshNode {
        WorldAabb bounds;
        int left = -1, right = -1;
        size_t start = 0, count = 0;
    };
    std::vector<MeshNode> meshTree_;
    std::vector<size_t> meshOrder_;
    float height_ = 1.8f;
    std::vector<Triangle> meshTriangles_;
    Vector3 meshMinimum_{}, meshMaximum_{};
    PrimitiveDrawer* primitiveDrawer_ = nullptr;
    int debugTextureHandle_ = -1;
    ColliderType colliderType_ = ColliderType::Sphere;
    Vector3 centerOffset_{};
    float radius_ = 0.5f;
    Vector3 halfExtents_{ 0.5f, 0.5f, 0.5f };
    std::string colliderName_;
    uint64_t runtimeId_ = 0;
    bool isTrigger_ = false;
    bool debugDrawEnabled_ = true;
    bool isColliding_ = false;
};
