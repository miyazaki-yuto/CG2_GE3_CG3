#include "ExplosionActions.h"

#include "BulletComponent.h"
#include "ExplosionComponent.h"
#include "PrefabManager.h"
#include "Scene.h"

#include <algorithm>

namespace {
// 実行中のシーンが持つ描画の道具。モデルやパーティクルを作るのに使う。
Graphics* FindGraphics(Scene& scene) {
    return scene.GetPrefabManager() != nullptr ? scene.GetPrefabManager()->GetGraphics() : nullptr;
}
} // namespace

GameObject* ExplosionActions::SpawnExplosion(Scene& scene, const Vector3& position, const Vector3& normal,
                                             float scale) {
    Graphics* graphics = FindGraphics(scene);
    if (graphics == nullptr) {
        return nullptr;
    }
    GameObject& explosion = scene.CreateGameObject("Explosion");
    explosion.GetTransform().SetPosition(position);
    explosion.AddComponent<ExplosionComponent>(graphics, normal, std::clamp(scale, 0.1f, 5.0f));
    return &explosion;
}

GameObject* ExplosionActions::FireBullet(Scene& scene, const Vector3& origin, const Vector3& direction,
                                         GameObject::Id shooter) {
    Graphics* graphics = FindGraphics(scene);
    if (graphics == nullptr || direction.Length() < 1e-5f) {
        return nullptr;
    }
    GameObject& bullet = scene.CreateGameObject("Bullet");
    bullet.GetTransform().SetPosition(origin);
    bullet.AddComponent<BulletComponent>(graphics, direction, shooter);
    return &bullet;
}
