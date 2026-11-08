#include "ColliderComponent.h"

#include "GameObject.h"
#include "CapsuleGeometry.h"
#include "PrimitiveDrawer.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <utility>

namespace {

float GetAxisValue(const Vector3& value, size_t axis) {
    return axis == 0 ? value.x : (axis == 1 ? value.y : value.z);
}

Vector3 GetWorldBasis(const Matrix4x4& matrix, size_t axis) {
    return {
        matrix.m[axis][0],
        matrix.m[axis][1],
        matrix.m[axis][2]
    };
}

Vector3 ClosestPointOnBox(
    const Vector3& point,
    const ColliderComponent::WorldBox& box) {
    Vector3 closest = box.center;
    const Vector3 difference = point - box.center;
    for (size_t axis = 0; axis < 3; ++axis) {
        const float distance = (std::clamp)(
            Vector3::Dot(difference, box.axes[axis]),
            -GetAxisValue(box.halfExtents, axis),
            GetAxisValue(box.halfExtents, axis));
        closest = closest + box.axes[axis] * distance;
    }
    return closest;
}

bool ComputeSphereBoxContact(
    const ColliderComponent::WorldSphere& sphere,
    const ColliderComponent::WorldBox& box,
    ColliderComponent::Contact& contact) {
    const Vector3 closest = ClosestPointOnBox(sphere.center, box);
    const Vector3 sphereToBox = closest - sphere.center;
    const float distanceSquared = Vector3::Dot(sphereToBox, sphereToBox);
    if (distanceSquared > sphere.radius * sphere.radius) {
        return false;
    }

    constexpr float kEpsilon = 0.000001f;
    if (distanceSquared > kEpsilon * kEpsilon) {
        const float distance = std::sqrt(distanceSquared);
        contact.normal = sphereToBox / distance;
        contact.penetration = sphere.radius - distance;
        return true;
    }

    // Sphere中心がBox内部にある場合、最近接点が中心と一致する。
    // 最も近い面の外へSphereを出す向きを選ぶ。
    const Vector3 localCenter = sphere.center - box.center;
    float nearestFaceDistance = (std::numeric_limits<float>::max)();
    Vector3 outward{ 1.0f, 0.0f, 0.0f };
    for (size_t axis = 0; axis < 3; ++axis) {
        const float projected = Vector3::Dot(localCenter, box.axes[axis]);
        const float faceDistance =
            GetAxisValue(box.halfExtents, axis) - std::abs(projected);
        if (faceDistance < nearestFaceDistance) {
            nearestFaceDistance = faceDistance;
            outward = box.axes[axis] * (projected >= 0.0f ? 1.0f : -1.0f);
        }
    }
    // 補正ではleft -= normalを行うため、外向きと逆をcontact normalにする。
    contact.normal = outward * -1.0f;
    contact.penetration = sphere.radius + nearestFaceDistance;
    return true;
}

float ProjectBoxRadius(
    const ColliderComponent::WorldBox& box,
    const Vector3& axis) {
    return box.halfExtents.x * std::abs(Vector3::Dot(box.axes[0], axis)) +
        box.halfExtents.y * std::abs(Vector3::Dot(box.axes[1], axis)) +
        box.halfExtents.z * std::abs(Vector3::Dot(box.axes[2], axis));
}

bool ComputeBoxContact(
    const ColliderComponent::WorldBox& left,
    const ColliderComponent::WorldBox& right,
    ColliderComponent::Contact& contact) {
    constexpr float kAxisEpsilon = 0.000001f;
    const Vector3 centerDifference = right.center - left.center;
    float minimumOverlap = (std::numeric_limits<float>::max)();
    Vector3 minimumAxis{ 1.0f, 0.0f, 0.0f };

    const auto testAxis = [&](Vector3 axis) {
        const float length = axis.Length();
        if (length <= kAxisEpsilon) {
            return true;
        }
        axis = axis / length;
        const float overlap = ProjectBoxRadius(left, axis) +
            ProjectBoxRadius(right, axis) -
            std::abs(Vector3::Dot(centerDifference, axis));
        if (overlap < 0.0f) {
            return false;
        }
        if (overlap < minimumOverlap) {
            minimumOverlap = overlap;
            minimumAxis = Vector3::Dot(centerDifference, axis) >= 0.0f
                ? axis
                : axis * -1.0f;
        }
        return true;
    };

    for (size_t axis = 0; axis < 3; ++axis) {
        if (!testAxis(left.axes[axis]) || !testAxis(right.axes[axis])) {
            return false;
        }
    }
    for (size_t leftAxis = 0; leftAxis < 3; ++leftAxis) {
        for (size_t rightAxis = 0; rightAxis < 3; ++rightAxis) {
            if (!testAxis(Cross(
                    left.axes[leftAxis], right.axes[rightAxis]))) {
                return false;
            }
        }
    }
    contact.normal = minimumAxis;
    contact.penetration = minimumOverlap;
    return true;
}

} // namespace

ColliderComponent::ColliderComponent(
    PrimitiveDrawer* primitiveDrawer,
    int debugTextureHandle,
    ColliderType colliderType)
    : primitiveDrawer_(primitiveDrawer),
      debugTextureHandle_(debugTextureHandle),
      colliderType_(colliderType) {
    static uint64_t nextRuntimeId = 0;
    runtimeId_ = ++nextRuntimeId;
    SetRenderOrder(kOverlayRenderOrder - 1);
    SetBlendMode(BlendMode::Normal);
}

void ColliderComponent::SetRadius(float radius) {
    if (!std::isfinite(radius))
        return;
    height_ = (std::max)(height_, 2 * radius);
    radius_ = (std::max)(radius, 0.001f);
}

void ColliderComponent::SetHalfExtents(const Vector3& halfExtents) {
    halfExtents_ = {
        (std::max)(std::abs(halfExtents.x), 0.001f),
        (std::max)(std::abs(halfExtents.y), 0.001f),
        (std::max)(std::abs(halfExtents.z), 0.001f)
    };
}

ColliderComponent::WorldSphere ColliderComponent::GetWorldSphere() const {
    WorldSphere sphere{};
    if (GetOwner() == nullptr) {
        sphere.radius = radius_;
        return sphere;
    }
    const Matrix4x4 world = GetOwner()->GetTransform().GetWorldMatrix();
    sphere.center = Transform(centerOffset_, world);
    const float scaleX = GetWorldBasis(world, 0).Length();
    const float scaleY = GetWorldBasis(world, 1).Length();
    const float scaleZ = GetWorldBasis(world, 2).Length();
    sphere.radius = radius_ * (std::max)({ scaleX, scaleY, scaleZ });
    return sphere;
}

ColliderComponent::WorldBox ColliderComponent::GetWorldBox() const {
    WorldBox box{};
    if (GetOwner() == nullptr) {
        box.center = centerOffset_;
        box.halfExtents = halfExtents_;
        return box;
    }

    const Matrix4x4 world = GetOwner()->GetTransform().GetWorldMatrix();
    box.center = Transform(centerOffset_, world);
    if (colliderType_ == ColliderType::Aabb) {
        const float maximum = (std::numeric_limits<float>::max)();
        Vector3 minimum{ maximum, maximum, maximum };
        Vector3 maximumValue{ -maximum, -maximum, -maximum };
        for (uint32_t cornerIndex = 0; cornerIndex < 8; ++cornerIndex) {
            const Vector3 localCorner = {
                centerOffset_.x +
                    ((cornerIndex & 1) != 0 ? halfExtents_.x : -halfExtents_.x),
                centerOffset_.y +
                    ((cornerIndex & 2) != 0 ? halfExtents_.y : -halfExtents_.y),
                centerOffset_.z +
                    ((cornerIndex & 4) != 0 ? halfExtents_.z : -halfExtents_.z)
            };
            const Vector3 corner = Transform(localCorner, world);
            minimum.x = (std::min)(minimum.x, corner.x);
            minimum.y = (std::min)(minimum.y, corner.y);
            minimum.z = (std::min)(minimum.z, corner.z);
            maximumValue.x = (std::max)(maximumValue.x, corner.x);
            maximumValue.y = (std::max)(maximumValue.y, corner.y);
            maximumValue.z = (std::max)(maximumValue.z, corner.z);
        }
        box.center = (minimum + maximumValue) * 0.5f;
        box.halfExtents = (maximumValue - minimum) * 0.5f;
        return box;
    }

    for (size_t axis = 0; axis < 3; ++axis) {
        Vector3 basis = GetWorldBasis(world, axis);
        const float length = basis.Length();
        if (length > 0.000001f) {
            basis = basis / length;
        }
        box.axes[axis] = basis;
        if (axis == 0) {
            box.halfExtents.x = halfExtents_.x * length;
        } else if (axis == 1) {
            box.halfExtents.y = halfExtents_.y * length;
        } else {
            box.halfExtents.z = halfExtents_.z * length;
        }
    }
    return box;
}

ColliderComponent::WorldAabb ColliderComponent::GetWorldAabb() const {
    if (colliderType_ == ColliderType::Capsule)
        return CapsuleGeometry::Bounds(GetWorldCapsule());
    if (colliderType_ == ColliderType::Mesh) {
        WorldAabb bounds;
        const float maximum = (std::numeric_limits<float>::max)();
        bounds.minimum = {maximum, maximum, maximum};
        bounds.maximum = {-maximum, -maximum, -maximum};
        const auto world =
            GetOwner() ? GetOwner()->GetTransform().GetWorldMatrix() : MakeIdentity4x4();
        for (int corner = 0; corner < 8; ++corner) {
            const auto point =
                Transform(centerOffset_ + Vector3{corner & 1 ? meshMaximum_.x : meshMinimum_.x,
                                                  corner & 2 ? meshMaximum_.y : meshMinimum_.y,
                                                  corner & 4 ? meshMaximum_.z : meshMinimum_.z},
                          world);
            bounds.minimum.x = (std::min)(bounds.minimum.x, point.x);
            bounds.minimum.y = (std::min)(bounds.minimum.y, point.y);
            bounds.minimum.z = (std::min)(bounds.minimum.z, point.z);
            bounds.maximum.x = (std::max)(bounds.maximum.x, point.x);
            bounds.maximum.y = (std::max)(bounds.maximum.y, point.y);
            bounds.maximum.z = (std::max)(bounds.maximum.z, point.z);
        }
        return bounds;
    }
    if (colliderType_ == ColliderType::Sphere) {
        const WorldSphere sphere = GetWorldSphere();
        const Vector3 radius{
            sphere.radius, sphere.radius, sphere.radius
        };
        return { sphere.center - radius, sphere.center + radius };
    }

    const WorldBox box = GetWorldBox();
    const Vector3 extent = {
        std::abs(box.axes[0].x) * box.halfExtents.x +
            std::abs(box.axes[1].x) * box.halfExtents.y +
            std::abs(box.axes[2].x) * box.halfExtents.z,
        std::abs(box.axes[0].y) * box.halfExtents.x +
            std::abs(box.axes[1].y) * box.halfExtents.y +
            std::abs(box.axes[2].y) * box.halfExtents.z,
        std::abs(box.axes[0].z) * box.halfExtents.x +
            std::abs(box.axes[1].z) * box.halfExtents.y +
            std::abs(box.axes[2].z) * box.halfExtents.z
    };
    return { box.center - extent, box.center + extent };
}

bool ColliderComponent::ComputeContact(
    const ColliderComponent& left,
    const ColliderComponent& right,
    Contact& contact) {
    if (left.colliderType_ == ColliderType::Capsule ||
        right.colliderType_ == ColliderType::Capsule) {
        const bool flip = left.colliderType_ != ColliderType::Capsule;
        CapsuleGeometry::Contact hit;
        if (!CapsuleGeometry::Distance(flip ? right.GetWorldCapsule() : left.GetWorldCapsule(),
                                       flip ? left : right, hit) ||
            hit.separation > 0)
            return false;
        contact.normal = hit.normal * (flip ? 1.f : -1.f);
        contact.penetration = -hit.separation;
        return true;
    }
    if (left.colliderType_ == ColliderType::Mesh) {
        if (right.colliderType_ == ColliderType::Mesh)
            return false;
        return left.ComputeMeshContact(right, contact);
    }
    if (right.colliderType_ == ColliderType::Mesh) {
        const bool hit = right.ComputeMeshContact(left, contact);
        if (hit)
            contact.normal = contact.normal * -1.f;
        return hit;
    }
    const bool leftSphere = left.colliderType_ == ColliderType::Sphere;
    const bool rightSphere = right.colliderType_ == ColliderType::Sphere;
    if (leftSphere && rightSphere) {
        const WorldSphere leftWorld = left.GetWorldSphere();
        const WorldSphere rightWorld = right.GetWorldSphere();
        const Vector3 difference = rightWorld.center - leftWorld.center;
        const float distanceSquared = Vector3::Dot(difference, difference);
        const float radius = leftWorld.radius + rightWorld.radius;
        if (distanceSquared > radius * radius) {
            return false;
        }
        constexpr float kEpsilon = 0.000001f;
        if (distanceSquared > kEpsilon * kEpsilon) {
            const float distance = std::sqrt(distanceSquared);
            contact.normal = difference / distance;
            contact.penetration = radius - distance;
        } else {
            contact.normal = { 1.0f, 0.0f, 0.0f };
            contact.penetration = radius;
        }
        return true;
    }
    if (leftSphere) {
        return ComputeSphereBoxContact(
            left.GetWorldSphere(), right.GetWorldBox(), contact);
    }
    if (rightSphere) {
        const bool collided = ComputeSphereBoxContact(
            right.GetWorldSphere(), left.GetWorldBox(), contact);
        contact.normal = contact.normal * -1.0f;
        return collided;
    }
    return ComputeBoxContact(left.GetWorldBox(), right.GetWorldBox(), contact);
}

bool ColliderComponent::Intersects(
    const ColliderComponent& left,
    const ColliderComponent& right) {
    Contact contact{};
    return ComputeContact(left, right, contact);
}

void ColliderComponent::DrawDebugBox(
    const WorldBox& box,
    const Vector4& color) {
    const Vector3 positions[8] = {
        { -0.5f, -0.5f, -0.5f }, { 0.5f, -0.5f, -0.5f },
        { -0.5f,  0.5f, -0.5f }, { 0.5f,  0.5f, -0.5f },
        { -0.5f, -0.5f,  0.5f }, { 0.5f, -0.5f,  0.5f },
        { -0.5f,  0.5f,  0.5f }, { 0.5f,  0.5f,  0.5f }
    };
    constexpr uint32_t indices[36] = {
        0, 2, 1, 1, 2, 3, 5, 7, 4, 4, 7, 6,
        4, 6, 0, 0, 6, 2, 1, 3, 5, 5, 3, 7,
        2, 6, 3, 3, 6, 7, 4, 0, 5, 5, 0, 1
    };
    Matrix4x4 world = MakeIdentity4x4();
    const float extents[3] = {
        box.halfExtents.x * 2.0f,
        box.halfExtents.y * 2.0f,
        box.halfExtents.z * 2.0f
    };
    for (size_t axis = 0; axis < 3; ++axis) {
        world.m[axis][0] = box.axes[axis].x * extents[axis];
        world.m[axis][1] = box.axes[axis].y * extents[axis];
        world.m[axis][2] = box.axes[axis].z * extents[axis];
    }
    world.m[3][0] = box.center.x;
    world.m[3][1] = box.center.y;
    world.m[3][2] = box.center.z;
    const UVTransform uv = {
        { 1.0f, 1.0f }, 0.0f, { 0.0f, 0.0f }
    };
    for (size_t triangle = 0; triangle < 12; ++triangle) {
        TextureVertexData vertices[3]{};
        for (size_t vertexIndex = 0; vertexIndex < 3; ++vertexIndex) {
            const Vector3 position = positions[indices[triangle * 3 + vertexIndex]];
            vertices[vertexIndex].position = {
                position.x, position.y, position.z, 1.0f
            };
            vertices[vertexIndex].texcoord = {
                vertexIndex == 1 ? 1.0f : 0.0f,
                vertexIndex == 2 ? 1.0f : 0.0f
            };
        }
        Vector3 normal = Cross(
            positions[indices[triangle * 3 + 1]] -
                positions[indices[triangle * 3]],
            positions[indices[triangle * 3 + 2]] -
                positions[indices[triangle * 3]]);
        normal.Normalize();
        for (TextureVertexData& vertex : vertices) {
            vertex.normal = normal;
        }
        primitiveDrawer_->DrawTriangle(
            vertices, world, color, debugTextureHandle_, uv, GetBlendMode());
    }
}

void ColliderComponent::Render() {
    if (!debugDrawEnabled_ || primitiveDrawer_ == nullptr ||
        debugTextureHandle_ < 0 || GetOwner() == nullptr) {
        return;
    }
    const Vector4 color = isColliding_
        ? Vector4{ 1.0f, 0.12f, 0.05f, 0.32f }
        : Vector4{ 0.1f, 1.0f, 0.25f, 0.22f };
    if (colliderType_ == ColliderType::Capsule) {
        DrawDebugCapsule(color);
        return;
    }
    if (colliderType_ == ColliderType::Sphere) {
        const WorldSphere sphere = GetWorldSphere();
        const Matrix4x4 world = MakeAffineMatrix(
            { sphere.radius, sphere.radius, sphere.radius },
            { 0.0f, 0.0f, 0.0f },
            sphere.center);
        const UVTransform uv = {
            { 1.0f, 1.0f }, 0.0f, { 0.0f, 0.0f }
        };
        primitiveDrawer_->DrawSphere(
            world, color, debugTextureHandle_, uv, GetBlendMode());
        return;
    }
    if (colliderType_ == ColliderType::Mesh) {
        const UVTransform uv{{1, 1}, 0, {0, 0}};
        const auto world = GetOwner()->GetTransform().GetWorldMatrix();
        for (const auto& triangle : meshTriangles_) {
            TextureVertexData vertices[3]{};
            auto normal = Cross(triangle[1] - triangle[0], triangle[2] - triangle[0]);
            normal.Normalize();
            for (size_t i = 0; i < 3; ++i) {
                const auto point = triangle[i] + centerOffset_;
                vertices[i].position = {point.x, point.y, point.z, 1};
                vertices[i].normal = normal;
            }
            primitiveDrawer_->DrawTriangle(vertices, world, color, debugTextureHandle_, uv,
                                           GetBlendMode());
        }
        return;
    }
    DrawDebugBox(GetWorldBox(), color);
}

bool ColliderComponent::Raycast(const Vector3& origin, const Vector3& direction, float maxDistance, float& distance, Vector3& normal) const {
    const auto finite = [](const Vector3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
    if (!finite(origin) || !finite(direction) || !std::isfinite(maxDistance) || maxDistance < 0.0f) { return false; }
    const double lengthSquared = static_cast<double>(direction.x)*direction.x + static_cast<double>(direction.y)*direction.y + static_cast<double>(direction.z)*direction.z;
    if (std::abs(lengthSquared - 1.0) > 0.001) { return false; }
    if (colliderType_ == ColliderType::Capsule)
        return CapsuleGeometry::Raycast(GetWorldCapsule(), origin, direction, maxDistance, distance,
                                        normal);
    if (colliderType_ == ColliderType::Mesh) {
        bool hit = false;
        float nearest = maxDistance;
        const auto world =
            GetOwner() ? GetOwner()->GetTransform().GetWorldMatrix() : MakeIdentity4x4();
        for (const auto& local : meshTriangles_) {
            const auto triangle = WorldTriangle(local, world);
            const auto e1 = triangle[1] - triangle[0], e2 = triangle[2] - triangle[0],
                       p = Cross(direction, e2);
            const double determinant = Vector3::Dot(e1, p);
            if (std::abs(determinant) < 1e-10)
                continue;
            const auto from = origin - triangle[0];
            const double u = Vector3::Dot(from, p) / determinant;
            if (u < 0 || u > 1)
                continue;
            const auto q = Cross(from, e1);
            const double v = Vector3::Dot(direction, q) / determinant;
            if (v < 0 || u + v > 1)
                continue;
            const double t = Vector3::Dot(e2, q) / determinant;
            if (t < 0 || t > nearest)
                continue;
            auto face = Cross(e1, e2);
            face.Normalize();
            if (Vector3::Dot(face, direction) > 0)
                face = face * -1.f;
            nearest = static_cast<float>(t);
            normal = face;
            hit = true;
        }
        if (hit)
            distance = nearest;
        return hit;
    }
    if (colliderType_ == ColliderType::Sphere) {
        const auto sphere = GetWorldSphere();
        const double x = static_cast<double>(origin.x)-sphere.center.x;
        const double y = static_cast<double>(origin.y)-sphere.center.y;
        const double z = static_cast<double>(origin.z)-sphere.center.z;
        const double b = x*direction.x+y*direction.y+z*direction.z;
        const double c = x*x+y*y+z*z-static_cast<double>(sphere.radius)*sphere.radius;
        if (c <= 0) { distance = 0; normal = direction * -1.0f; return true; }
        const double discriminant = b*b-lengthSquared*c;
        if (discriminant < 0) { return false; }
        const double t = (-b-std::sqrt(discriminant))/lengthSquared;
        if (t < 0 || t > maxDistance) { return false; }
        distance = static_cast<float>(t);
        normal = origin+direction*distance-sphere.center; normal.Normalize(); return true;
    }
    const auto box = GetWorldBox();
    const Vector3 offset = origin-box.center;
    const float half[3] = {box.halfExtents.x,box.halfExtents.y,box.halfExtents.z};
    double entry = 0, exit = maxDistance;
    Vector3 entryNormal = direction * -1.0f;
    for (size_t axis = 0; axis < 3; ++axis) {
        const double o = Vector3::Dot(offset,box.axes[axis]);
        const double d = Vector3::Dot(direction,box.axes[axis]);
        if (std::abs(d) < 1e-12) { if (o < -half[axis] || o > half[axis]) { return false; } continue; }
        double a = (-half[axis]-o)/d, b = (half[axis]-o)/d;
        Vector3 face = box.axes[axis] * -1.0f;
        if (a > b) { std::swap(a,b); face = box.axes[axis]; }
        if (a > entry) { entry = a; entryNormal = face; }
        exit = (std::min)(exit,b);
        if (entry > exit) { return false; }
    }
    distance = static_cast<float>(entry); normal = entryNormal; return true;
}
namespace {
Vector3 ClosestTrianglePoint(const Vector3& point, const ColliderComponent::Triangle& t) {
    const auto ab = t[1] - t[0], ac = t[2] - t[0], ap = point - t[0];
    const float d1 = Vector3::Dot(ab, ap), d2 = Vector3::Dot(ac, ap);
    if (d1 <= 0 && d2 <= 0)
        return t[0];
    const auto bp = point - t[1];
    const float d3 = Vector3::Dot(ab, bp), d4 = Vector3::Dot(ac, bp);
    if (d3 >= 0 && d4 <= d3)
        return t[1];
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0)
        return t[0] + ab * (d1 / (d1 - d3));
    const auto cp = point - t[2];
    const float d5 = Vector3::Dot(ab, cp), d6 = Vector3::Dot(ac, cp);
    if (d6 >= 0 && d5 <= d6)
        return t[2];
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0)
        return t[0] + ac * (d2 / (d2 - d6));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0)
        return t[1] + (t[2] - t[1]) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const float denominator = 1 / (va + vb + vc);
    return t[0] + ab * (vb * denominator) + ac * (vc * denominator);
}
bool TriangleBoxContact(const ColliderComponent::Triangle& t,
                        const ColliderComponent::WorldBox& box,
                        ColliderComponent::Contact& contact) {
    const Vector3 vertices[] = {t[0] - box.center, t[1] - box.center, t[2] - box.center};
    const Vector3 edges[] = {t[1] - t[0], t[2] - t[1], t[0] - t[2]};
    auto normal = Cross(edges[0], edges[1]);
    const float length = normal.Length();
    if (length < 1e-8f)
        return false;
    normal = normal / length;
    const auto separates = [&](const Vector3& axis) {
        if (Vector3::Dot(axis, axis) < 1e-12f)
            return false;
        const float a = Vector3::Dot(vertices[0], axis), b = Vector3::Dot(vertices[1], axis),
                    c = Vector3::Dot(vertices[2], axis), radius = ProjectBoxRadius(box, axis);
        return (std::min)({a, b, c}) > radius + 1e-6f || (std::max)({a, b, c}) < -radius - 1e-6f;
    };
    if (separates(normal))
        return false;
    for (const auto& axis : box.axes) {
        if (separates(axis))
            return false;
        for (const auto& edge : edges)
            if (separates(Cross(axis, edge)))
                return false;
    }
    const float signedDistance = Vector3::Dot(box.center - t[0], normal);
    contact.normal = signedDistance >= 0 ? normal : normal * -1.f;
    contact.penetration = (std::max)(0.f, ProjectBoxRadius(box, normal) - std::abs(signedDistance));
    return true;
}
} // namespace
bool ColliderComponent::SetMeshTriangles(std::vector<Triangle> triangles, std::string& error) {
    if (triangles.empty() || triangles.size() > 1000000) {
        error = "Mesh Colliderには1〜1000000枚の三角形が必要です。";
        return false;
    }
    const float maximum = (std::numeric_limits<float>::max)();
    Vector3 low{maximum, maximum, maximum}, high{-maximum, -maximum, -maximum};
    for (const auto& triangle : triangles) {
        for (const auto& vertex : triangle) {
            if (!std::isfinite(vertex.x) || !std::isfinite(vertex.y) || !std::isfinite(vertex.z)) {
                error = "Mesh Colliderの頂点が不正です。";
                return false;
            }
            low.x = (std::min)(low.x, vertex.x);
            low.y = (std::min)(low.y, vertex.y);
            low.z = (std::min)(low.z, vertex.z);
            high.x = (std::max)(high.x, vertex.x);
            high.y = (std::max)(high.y, vertex.y);
            high.z = (std::max)(high.z, vertex.z);
        }
        const auto area = Cross(triangle[1] - triangle[0], triangle[2] - triangle[0]);
        const float length = area.Length();
        if (!std::isfinite(length) || length < 1e-8f) {
            error = "Mesh Colliderに面積のない三角形があります。";
            return false;
        }
    }
    meshTriangles_ = std::move(triangles);
    BuildMeshTree();
    meshMinimum_ = low;
    meshMaximum_ = high;
    error.clear();
    return true;
}
bool ColliderComponent::LoadStaticMesh(const std::string& filePath, std::string& error) {
    Assimp::Importer importer;
    const auto* scene = importer.ReadFile(
        filePath, aiProcess_Triangulate | aiProcess_JoinIdenticalVertices |
                      aiProcess_ConvertToLeftHanded | aiProcess_PreTransformVertices |
                      aiProcess_SortByPType | aiProcess_ValidateDataStructure);
    if (!scene || !scene->mRootNode) {
        error = "Mesh Colliderのモデルを読み込めません: " + std::string(importer.GetErrorString());
        return false;
    }
    std::vector<Triangle> triangles;
    for (unsigned int meshIndex = 0; meshIndex < scene->mNumMeshes; ++meshIndex) {
        const auto& mesh = *scene->mMeshes[meshIndex];
        for (unsigned int i = 0; i < mesh.mNumFaces; ++i) {
            const auto& face = mesh.mFaces[i];
            if (face.mNumIndices != 3)
                continue;
            Triangle triangle{};
            for (size_t n = 0; n < 3; ++n) {
                const auto& p = mesh.mVertices[face.mIndices[n]];
                triangle[n] = {p.x, p.y, p.z};
            }
            if (Cross(triangle[1] - triangle[0], triangle[2] - triangle[0]).Length() < 1e-8f)
                continue;
            triangles.push_back(triangle);
            if (triangles.size() > 1000000) {
                error = "Mesh Colliderの三角形上限を超えました。";
                return false;
            }
        }
    }
    if (!SetMeshTriangles(std::move(triangles), error))
        return false;
    colliderType_ = ColliderType::Mesh;
    return true;
}
ColliderComponent::Triangle ColliderComponent::WorldTriangle(const Triangle& triangle,
                                                             const Matrix4x4& world) const {
    Triangle result{};
    for (size_t i = 0; i < 3; ++i)
        result[i] = Transform(triangle[i] + centerOffset_, world);
    return result;
}
bool ColliderComponent::ComputeMeshContact(const ColliderComponent& other, Contact& contact) const {
    bool hit = false;
    float deepest = -1;
    const auto bounds = other.GetWorldAabb();
    const bool sphere = other.GetColliderType() == ColliderType::Sphere;
    const auto ball = other.GetWorldSphere();
    const auto box = other.GetWorldBox();
    const auto world = GetOwner() ? GetOwner()->GetTransform().GetWorldMatrix() : MakeIdentity4x4();
    for (const auto& local : meshTriangles_) {
        const auto triangle = WorldTriangle(local, world);
        if (Cross(triangle[1] - triangle[0], triangle[2] - triangle[0]).Length() < 1e-8f)
            continue;
        bool separated = false;
        for (size_t axis = 0; axis < 3; ++axis) {
            const float a = GetAxisValue(triangle[0], axis), b = GetAxisValue(triangle[1], axis),
                        c = GetAxisValue(triangle[2], axis);
            if ((std::max)({a, b, c}) < GetAxisValue(bounds.minimum, axis) ||
                (std::min)({a, b, c}) > GetAxisValue(bounds.maximum, axis)) {
                separated = true;
                break;
            }
        }
        if (separated)
            continue;
        Contact candidate{};
        if (sphere) {
            const auto closest = ClosestTrianglePoint(ball.center, triangle);
            const auto delta = ball.center - closest;
            const float length = delta.Length();
            if (length > ball.radius)
                continue;
            if (length > 1e-6f)
                candidate.normal = delta / length;
            else {
                candidate.normal = Cross(triangle[1] - triangle[0], triangle[2] - triangle[0]);
                candidate.normal.Normalize();
                if (Vector3::Dot(candidate.normal, ball.center - triangle[0]) < 0)
                    candidate.normal = candidate.normal * -1.f;
            }
            candidate.penetration = ball.radius - length;
        } else if (!TriangleBoxContact(triangle, box, candidate))
            continue;
        if (candidate.penetration > deepest) {
            deepest = candidate.penetration;
            contact = candidate;
            hit = true;
        }
    }
    return hit;
}
