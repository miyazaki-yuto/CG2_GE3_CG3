#pragma once

#include "GameObject.h"
#include "ParticleDrawer.h"
#include "RendererComponent.h"

#include <vector>

class Graphics;

// まっすぐ飛ぶ光る弾。何かに当たったらその場にExplosionComponentを作り、自分は消える。
// 当たり判定はColliderへのレイと、Colliderのないモデルの外接箱の両方で行う。
class BulletComponent final : public RendererComponent {
public:
    // shooterは撃った本人。自分の体には当たらない。
    BulletComponent(Graphics* graphics, const Vector3& direction, GameObject::Id shooter);

    void Update(float deltaTime) override;
    void Render() override;

    static constexpr float kSpeed = 140.0f;   // m/秒
    static constexpr float kLifetime = 4.0f;  // 何にも当たらなければこの秒数で消える

private:
    struct Hit {
        bool found = false;
        float distance = 0.0f;
        Vector3 point{};
        Vector3 normal{0, 1, 0};
    };
    Hit Cast(const Vector3& from, float distance) const;
    void Explode(const Hit& hit);

    Graphics* graphics_ = nullptr;
    ParticleDrawer* particleDrawer_ = nullptr;
    Vector3 direction_{0, 0, 1};
    GameObject::Id shooter_ = 0;
    float age_ = 0.0f;
    // 撃ってから飛んだ距離。遠くで当たるほど爆発を大きくする。
    float travelled_ = 0.0f;
    int texture_ = -1;
    bool begun_ = false;
    // 光の尾に使う、少し前までの位置。
    std::vector<Vector3> trail_;
    std::vector<ParticleRenderData> renderBuffer_;
};
