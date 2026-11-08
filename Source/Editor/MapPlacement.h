#pragma once
#include "Matrix4x4.h"
#include "Vector3.h"

#include <vector>

// Where a placed thing goes, ARK-style: from the point and surface the crosshair hits, its bottom
// sits on the surface (or its side against a wall), snapped to the grid or free. Pure math, so the
// rules can be tested without the editor.
namespace MapPlacement {
struct Box {
    Vector3 min{}, max{};
    Vector3 Size() const { return max - min; }
    Vector3 Center() const { return (min + max) * 0.5f; }
};
struct Settings {
    bool grid = true;
    float gridSize = 1.0f;
    int heightSteps = 0;          // Shift+wheel or PageUp/PageDown: grid steps (grid) or freeHeightStep (free).
    float freeHeightStep = 0.25f;
    float HeightStep() const { return grid ? (gridSize > 0.01f ? gridSize : 0.01f) : freeHeightStep; }
};
struct Result {
    Vector3 position{};   // The placed object's origin.
    float yaw = 0;        // Radians around Y.
    Box world;            // Its box in the world, for the ghost and the overlap check.
    float heightOffset = 0; // How far the height steps lifted it off the surface (negative: sunk in).
};

// The box of local bounds after scaling and turning around Y, the way the engine's transform does.
Box Transformed(const Box& local, const Vector3& scale, float yaw, const Vector3& position = {});
// Places an object whose unscaled local bounds are local, at the surface hit (point and normal).
Result Place(const Vector3& point, const Vector3& normal, const Box& local, const Vector3& scale, float yaw,
             const Settings& settings);
// True when the boxes share space; touching faces (within tolerance) do not count.
bool Overlaps(const Box& a, const Box& b, float tolerance = 0.01f);
// Ray against a box: distance along the (unit) direction and the face normal of the entry point.
bool RayBox(const Vector3& origin, const Vector3& direction, const Box& box, float& distance, Vector3& normal);
// Ray against a box placed by a world matrix: the hit in world space.
bool RayOrientedBox(const Vector3& origin, const Vector3& direction, const Box& local, const Matrix4x4& world, float& distance,
                    Vector3& normal);
// Ray against a model's triangles (model space, three points each, as Model keeps them for picking)
// placed by a world matrix: the nearest hit in world space, its normal facing back at the ray.
bool RayTriangles(const Vector3& origin, const Vector3& direction, const std::vector<Vector3>& triangles, const Matrix4x4& world,
                  float& distance, Vector3& normal);
// True when other only holds placed up rather than being in its way: other's top is at most a little
// above placed's bottom (uneven ground, a base sunk a bit into the floor).
bool RestsOn(const Box& placed, const Box& other);
// The rotation step: 90 degrees on the grid, 15 freely.
float StepYaw(float yaw, bool grid, int steps);
} // namespace MapPlacement
