#pragma once

#include "GameObject.h"
#include "Vector3.h"

class Scene;

// 爆発と爆発する弾を作る入口。Visual Scriptのノード「爆発を起こす」「爆発する弾を撃つ」と、
// 左クリックで撃つ処理（GameScene）が同じ関数を使う。作れなかったときはnullptrを返す。
namespace ExplosionActions {

// positionで爆発させる。normalは当たった面の向き（破片と火花がこの向きへ多く飛ぶ）。scaleは1が標準。
GameObject* SpawnExplosion(Scene& scene, const Vector3& position, const Vector3& normal, float scale);

// originからdirectionへ弾を撃つ。何かに当たるとその場で爆発する。shooterの体には当たらない。
GameObject* FireBullet(Scene& scene, const Vector3& origin, const Vector3& direction, GameObject::Id shooter);

} // namespace ExplosionActions
