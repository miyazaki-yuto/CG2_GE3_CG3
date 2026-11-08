#pragma once
#include "MapPlacement.h"

#include <string>

class GameObject;
class PrimitiveDrawer;
class Scene;

// How placed things are kept in a scene: under a "Map" object, in one folder object per category,
// so the hierarchy stays tidy and removing a placed thing removes all of it.
namespace MapScene {
constexpr const char* kRootTag = "MapRoot";
constexpr const char* kCategoryTag = "MapCategory";
GameObject& Root(Scene& scene);
GameObject& Category(Scene& scene, const std::string& name);
// The folders themselves are never removed by aiming at them.
bool IsContainer(const GameObject& object);
// The whole placed thing an aimed-at part belongs to (the child of a category); for anything not
// placed through the map editor, the object itself.
GameObject* InstanceOf(GameObject& part);
// The model or Prefab the thing was made from, for picking it back into the hotbar.
std::string AssetOf(const GameObject& object);
// The bounds of every model in the object and its children, in the object's own space (as if it
// stood at the origin unturned and unscaled). False when it has no model with bounds.
bool LocalBounds(const GameObject& object, MapPlacement::Box& bounds);
// The same box in the world, for overlap checks against things already placed.
bool WorldBounds(const GameObject& object, MapPlacement::Box& bounds);
// Adds a box collider that fits the bounds, unless the object (or a child) already has one.
// With useShape, a model on the object itself gets a collider of its own triangles instead (ground,
// slopes): a box over uneven ground would make everyone walk on its highest point.
bool FitCollider(GameObject& object, const MapPlacement::Box& local, PrimitiveDrawer* drawer, int debugTexture,
                 bool useShape = false);
// Ground-like: wide and flat for its size, so its own shape makes a better collider than a box.
bool LooksLikeGround(const MapPlacement::Box& local);
} // namespace MapScene
