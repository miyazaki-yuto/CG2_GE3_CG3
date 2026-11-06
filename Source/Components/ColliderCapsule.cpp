#include "ColliderComponent.h"
#include "CapsuleGeometry.h"
#include "GameObject.h"
#include "PrimitiveDrawer.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>

void ColliderComponent::SetHeight(float height) {
    if (std::isfinite(height))
        height_ = (std::max)(2 * radius_, height);
}
ColliderComponent::WorldCapsule ColliderComponent::GetWorldCapsule() const {
    const auto world = GetOwner() ? GetOwner()->GetTransform().GetWorldMatrix() : MakeIdentity4x4();
    const auto length = [&](int axis) {
        return Vector3{world.m[axis][0], world.m[axis][1], world.m[axis][2]}.Length();
    };
    const float radius = radius_ * (std::max)(length(0), length(2));
    const float half = (std::max)(0.f, (std::max)(height_, 2 * radius_) * length(1) * .5f - radius);
    const auto center = Transform(centerOffset_, world);
    return {center - Vector3{0, half, 0}, center + Vector3{0, half, 0}, radius};
}
void ColliderComponent::BuildMeshTree() {
    meshOrder_.resize(meshTriangles_.size());
    std::iota(meshOrder_.begin(), meshOrder_.end(), size_t{0});
    meshTree_.clear();
    const auto bounds = [&](size_t start, size_t count) {
        WorldAabb b{meshTriangles_[meshOrder_[start]][0], meshTriangles_[meshOrder_[start]][0]};
        for (size_t i = start; i < start + count; ++i)
            for (auto p : meshTriangles_[meshOrder_[i]]) {
                b.minimum = {(std::min)(b.minimum.x, p.x), (std::min)(b.minimum.y, p.y),
                             (std::min)(b.minimum.z, p.z)};
                b.maximum = {(std::max)(b.maximum.x, p.x), (std::max)(b.maximum.y, p.y),
                             (std::max)(b.maximum.z, p.z)};
            }
        return b;
    };
    std::function<int(size_t, size_t)> build = [&](size_t start, size_t count) {
        const int id = static_cast<int>(meshTree_.size());
        meshTree_.push_back({bounds(start, count), -1, -1, start, count});
        if (count <= 8)
            return id;
        const auto size = meshTree_[id].bounds.maximum - meshTree_[id].bounds.minimum;
        int axis = size.x > size.y ? (size.x > size.z ? 0 : 2) : (size.y > size.z ? 1 : 2);
        const auto coordinate = [&](size_t index) {
            const auto& t = meshTriangles_[index];
            Vector3 c = (t[0] + t[1] + t[2]) / 3;
            return axis == 0 ? c.x : axis == 1 ? c.y : c.z;
        };
        size_t middle = start + count / 2;
        std::nth_element(meshOrder_.begin() + start, meshOrder_.begin() + middle,
                         meshOrder_.begin() + start + count,
                         [&](size_t a, size_t b) { return coordinate(a) < coordinate(b); });
        const int left = build(start, count / 2), right = build(middle, count - count / 2);
        meshTree_[id].left = left;
        meshTree_[id].right = right;
        return id;
    };
    if (!meshTriangles_.empty())
        build(0, meshTriangles_.size());
}
void ColliderComponent::QueryMeshTriangles(const WorldAabb& bounds,
                                           std::vector<Triangle>& triangles) const {
    if (meshTree_.empty())
        return;
    const auto world = GetOwner() ? GetOwner()->GetTransform().GetWorldMatrix() : MakeIdentity4x4();
    // Inverse can be singular under a zero scale; such a collider has no valid surface.
    const auto inverse = Inverse(world);
    for (const auto& row : inverse.m)
        for (float v : row)
            if (!std::isfinite(v))
                return;
    WorldAabb local{};
    for (int i = 0; i < 8; ++i) {
        Vector3 p = Transform({i & 1 ? bounds.maximum.x : bounds.minimum.x,
                               i & 2 ? bounds.maximum.y : bounds.minimum.y,
                               i & 4 ? bounds.maximum.z : bounds.minimum.z},
                              inverse) -
                    centerOffset_;
        if (i == 0)
            local = {p, p};
        else {
            local.minimum = {(std::min)(local.minimum.x, p.x), (std::min)(local.minimum.y, p.y),
                             (std::min)(local.minimum.z, p.z)};
            local.maximum = {(std::max)(local.maximum.x, p.x), (std::max)(local.maximum.y, p.y),
                             (std::max)(local.maximum.z, p.z)};
        }
    }
    const auto overlaps = [&](const WorldAabb& b) {
        return local.minimum.x <= b.maximum.x && local.maximum.x >= b.minimum.x &&
               local.minimum.y <= b.maximum.y && local.maximum.y >= b.minimum.y &&
               local.minimum.z <= b.maximum.z && local.maximum.z >= b.minimum.z;
    };
    std::vector<int> stack{0};
    while (!stack.empty()) {
        int id = stack.back();
        stack.pop_back();
        const auto& node = meshTree_[id];
        if (!overlaps(node.bounds))
            continue;
        if (node.left >= 0) {
            stack.push_back(node.left);
            stack.push_back(node.right);
        } else
            for (size_t i = node.start; i < node.start + node.count; ++i)
                triangles.push_back(WorldTriangle(meshTriangles_[meshOrder_[i]], world));
    }
}
void ColliderComponent::DrawDebugCapsule(const Vector4& color) {
    const auto c = GetWorldCapsule();
    constexpr float pi = 3.14159265359f;
    constexpr int segments = 12, hemisphereRings = 5, rings = 11;
    const auto vertex = [&](int ring, int segment) {
        const bool lower = ring <= hemisphereRings;
        const float latitude =
            lower ? -pi * .5f + pi * .5f * static_cast<float>(ring) / hemisphereRings
                  : pi * .5f * static_cast<float>(ring - hemisphereRings - 1) / hemisphereRings;
        const float angle = 2 * pi * static_cast<float>(segment) / segments;
        Vector3 n{std::cos(latitude) * std::cos(angle), std::sin(latitude),
                  std::cos(latitude) * std::sin(angle)};
        const auto p = (lower ? c.a : c.b) + n * c.radius;
        TextureVertexData v{};
        v.position = {p.x, p.y, p.z, 1};
        v.normal = n;
        return v;
    };
    const UVTransform uv{{1, 1}, 0, {0, 0}};
    std::vector<TextureVertexData> mesh;
    mesh.reserve(rings * segments * 6);
    for (int ring = 0; ring < rings; ++ring)
        for (int s = 0; s < segments; ++s) {
            TextureVertexData vertices[3] = {vertex(ring, s), vertex(ring + 1, s),
                                             vertex(ring + 1, s + 1)};
            mesh.insert(mesh.end(), std::begin(vertices), std::end(vertices));
            vertices[1] = vertices[2];
            vertices[2] = vertex(ring, s + 1);
            mesh.insert(mesh.end(), std::begin(vertices), std::end(vertices));
        }
    primitiveDrawer_->DrawTriangleBatch(mesh.data(), static_cast<uint32_t>(mesh.size()),
                                        MakeIdentity4x4(), color, debugTextureHandle_, uv,
                                        GetBlendMode(), false);
}
