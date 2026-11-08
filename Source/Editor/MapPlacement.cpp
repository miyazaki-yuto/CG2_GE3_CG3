#include "MapPlacement.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
constexpr float kPi = 3.14159265358979f;

float Snap(float value, float step) { return std::round(value / step) * step; }
} // namespace

MapPlacement::Box MapPlacement::Transformed(const Box& local, const Vector3& scale, float yaw, const Vector3& position) {
    const Matrix4x4 world = MakeAffineMatrix(scale, {0, yaw, 0}, position);
    Box result{{(std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)()},
               {-(std::numeric_limits<float>::max)(), -(std::numeric_limits<float>::max)(), -(std::numeric_limits<float>::max)()}};
    for (int corner = 0; corner < 8; ++corner) {
        const Vector3 point = Transform({corner & 1 ? local.max.x : local.min.x, corner & 2 ? local.max.y : local.min.y,
                                         corner & 4 ? local.max.z : local.min.z},
                                        world);
        result.min = {(std::min)(result.min.x, point.x), (std::min)(result.min.y, point.y), (std::min)(result.min.z, point.z)};
        result.max = {(std::max)(result.max.x, point.x), (std::max)(result.max.y, point.y), (std::max)(result.max.z, point.z)};
    }
    return result;
}

MapPlacement::Result MapPlacement::Place(const Vector3& point, const Vector3& normal, const Box& local, const Vector3& scale,
                                         float yaw, const Settings& settings) {
    // The box of the object at the origin; the result moves it so its box ends where it should.
    const Box turned = Transformed(local, scale, yaw);
    const Vector3 size = turned.Size();
    const float grid = (std::max)(0.01f, settings.gridSize);
    Vector3 lowest{point.x - size.x * 0.5f, point.y, point.z - size.z * 0.5f}; // The world box's min corner.

    const float ax = std::fabs(normal.x), ay = std::fabs(normal.y), az = std::fabs(normal.z);
    if (ay >= ax && ay >= az) {
        // A floor or a top: stand on it. A ceiling: hang under it.
        lowest.y = normal.y >= 0 ? point.y : point.y - size.y;
        if (settings.grid) {
            lowest.x = Snap(lowest.x, grid);
            lowest.z = Snap(lowest.z, grid);
        }
    } else {
        // A wall: the side touches it, centred on the point.
        lowest.y = point.y - size.y * 0.5f;
        if (ax >= az) {
            lowest.x = normal.x > 0 ? point.x : point.x - size.x;
            if (settings.grid) lowest.z = Snap(lowest.z, grid);
        } else {
            lowest.z = normal.z > 0 ? point.z : point.z - size.z;
            if (settings.grid) lowest.x = Snap(lowest.x, grid);
        }
        if (settings.grid) lowest.y = Snap(lowest.y, grid);
    }
    const float lift = static_cast<float>(settings.heightSteps) * settings.HeightStep();
    lowest.y += lift;

    Result result;
    result.yaw = yaw;
    result.heightOffset = lift;
    result.position = lowest - turned.min;
    result.world = {lowest, lowest + size};
    return result;
}

bool MapPlacement::Overlaps(const Box& a, const Box& b, float tolerance) {
    return a.min.x < b.max.x - tolerance && b.min.x < a.max.x - tolerance && a.min.y < b.max.y - tolerance &&
           b.min.y < a.max.y - tolerance && a.min.z < b.max.z - tolerance && b.min.z < a.max.z - tolerance;
}

bool MapPlacement::RayBox(const Vector3& origin, const Vector3& direction, const Box& box, float& distance, Vector3& normal) {
    float nearest = -(std::numeric_limits<float>::max)(), farthest = (std::numeric_limits<float>::max)();
    Vector3 entry{};
    const float o[3] = {origin.x, origin.y, origin.z}, d[3] = {direction.x, direction.y, direction.z};
    const float lo[3] = {box.min.x, box.min.y, box.min.z}, hi[3] = {box.max.x, box.max.y, box.max.z};
    for (int axis = 0; axis < 3; ++axis) {
        if (std::fabs(d[axis]) < 1e-8f) {
            if (o[axis] < lo[axis] || o[axis] > hi[axis]) return false;
            continue;
        }
        float t1 = (lo[axis] - o[axis]) / d[axis], t2 = (hi[axis] - o[axis]) / d[axis];
        float sign = -1;
        if (t1 > t2) {
            std::swap(t1, t2);
            sign = 1;
        }
        if (t1 > nearest) {
            nearest = t1;
            entry = {axis == 0 ? sign : 0, axis == 1 ? sign : 0, axis == 2 ? sign : 0};
        }
        farthest = (std::min)(farthest, t2);
        if (nearest > farthest) return false;
    }
    if (farthest < 0) return false;
    // Starting inside counts as a hit right away, facing back at the viewer.
    if (nearest < 0) {
        distance = 0;
        normal = direction * -1.0f;
        return true;
    }
    distance = nearest;
    normal = entry;
    return true;
}

bool MapPlacement::RayOrientedBox(const Vector3& origin, const Vector3& direction, const Box& local, const Matrix4x4& world,
                                  float& distance, Vector3& normal) {
    const Matrix4x4 inverse = Inverse(world);
    const Vector3 localOrigin = Transform(origin, inverse);
    Vector3 localDirection = Transform(origin + direction, inverse) - localOrigin;
    const float stretch = localDirection.Length();
    if (stretch < 1e-8f) return false;
    localDirection.Normalize();
    float localDistance = 0;
    Vector3 localNormal{};
    if (!RayBox(localOrigin, localDirection, local, localDistance, localNormal)) return false;
    const Vector3 hit = Transform(localOrigin + localDirection * localDistance, world);
    distance = (hit - origin).Length();
    // Normals follow the inverse transpose (row vectors: n' = n * inverse^T), so scale does not tilt them.
    const float n[3] = {localNormal.x, localNormal.y, localNormal.z};
    float w[3]{};
    for (int k = 0; k < 3; ++k) {
        w[k] = inverse.m[k][0] * n[0] + inverse.m[k][1] * n[1] + inverse.m[k][2] * n[2];
    }
    normal = {w[0], w[1], w[2]};
    normal.Normalize();
    return true;
}

bool MapPlacement::RayTriangles(const Vector3& origin, const Vector3& direction, const std::vector<Vector3>& triangles,
                                const Matrix4x4& world, float& distance, Vector3& normal) {
    if (triangles.size() < 3) return false;
    const Matrix4x4 inverse = Inverse(world);
    const Vector3 localOrigin = Transform(origin, inverse);
    Vector3 localDirection = Transform(origin + direction, inverse) - localOrigin;
    if (localDirection.Length() < 1e-8f) return false;
    localDirection.Normalize();
    float best = (std::numeric_limits<float>::max)();
    Vector3 bestNormal{};
    // Moller-Trumbore, both faces: ground made of single-sided planes is hit from either side.
    for (size_t i = 0; i + 2 < triangles.size(); i += 3) {
        const Vector3& a = triangles[i];
        const Vector3 e1 = triangles[i + 1] - a, e2 = triangles[i + 2] - a;
        const Vector3 p = Cross(localDirection, e2);
        const float det = Vector3::Dot(e1, p);
        if (std::fabs(det) < 1e-12f) continue;
        const float inv = 1.0f / det;
        const Vector3 s = localOrigin - a;
        const float u = Vector3::Dot(s, p) * inv;
        if (u < 0.0f || u > 1.0f) continue;
        const Vector3 q = Cross(s, e1);
        const float v = Vector3::Dot(localDirection, q) * inv;
        if (v < 0.0f || u + v > 1.0f) continue;
        const float t = Vector3::Dot(e2, q) * inv;
        if (t > 1e-5f && t < best) {
            best = t;
            bestNormal = Cross(e1, e2);
        }
    }
    if (best == (std::numeric_limits<float>::max)()) return false;
    const Vector3 hit = Transform(localOrigin + localDirection * best, world);
    distance = (hit - origin).Length();
    // Normals follow the inverse transpose, as in RayOrientedBox.
    const float n[3] = {bestNormal.x, bestNormal.y, bestNormal.z};
    float w[3]{};
    for (int k = 0; k < 3; ++k) w[k] = inverse.m[k][0] * n[0] + inverse.m[k][1] * n[1] + inverse.m[k][2] * n[2];
    normal = {w[0], w[1], w[2]};
    if (normal.Length() < 1e-12f) return false;
    normal.Normalize();
    if (Vector3::Dot(normal, direction) > 0) normal = normal * -1.0f;
    return true;
}

bool MapPlacement::RestsOn(const Box& placed, const Box& other) {
    const float height = placed.max.y - placed.min.y;
    const float allowance = (std::max)(0.2f, height * 0.35f);
    return other.max.y - placed.min.y <= allowance && other.min.y < placed.min.y;
}

float MapPlacement::StepYaw(float yaw, bool grid, int steps) {
    const float step = (grid ? 90.0f : 15.0f) * kPi / 180.0f;
    float result = yaw + step * static_cast<float>(steps);
    if (grid) result = std::round(result / step) * step; // Free angles become clean again on the grid.
    const float full = 2 * kPi;
    result = std::fmod(result, full);
    if (result < 0) result += full;
    return result;
}
