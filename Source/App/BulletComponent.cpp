#include "BulletComponent.h"

#include "AssetManager.h"
#include "ExplosionActions.h"
#include "Graphics.h"
#include "Matrix4x4.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "Scene.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace {
constexpr size_t kTrailLength = 14;

// 爆発の部品や空などには当てない。
bool IsIgnoredTarget(const GameObject& object) {
    const std::string& name = object.GetName();
    for (std::string_view prefix : {"Explosion", "Mushroom", "Bullet", "Sky"}) {
        if (name.rfind(prefix, 0) == 0) {
            return true;
        }
    }
    return false;
}

// 撃った本人か、その子・孫か。
bool BelongsTo(const GameObject& object, GameObject::Id shooter) {
    for (const GameObject* current = &object; current != nullptr; current = current->GetParent()) {
        if (current->GetId() == shooter) {
            return true;
        }
    }
    return false;
}
} // namespace

BulletComponent::BulletComponent(Graphics* graphics, const Vector3& direction, GameObject::Id shooter)
    : graphics_(graphics), direction_(direction), shooter_(shooter) {
    direction_.Normalize();
    SetRenderOrder(kTransparentRenderOrder + 40);
}

BulletComponent::Hit BulletComponent::Cast(const Vector3& from, float distance) const {
    Hit best;
    Scene* scene = GetOwner()->GetScene();
    Scene::RaycastHit rayHit;
    if (scene->Raycast(from, direction_, distance, rayHit, 0xFFFFFFFFu, false, shooter_) &&
        rayHit.object != nullptr && !IsIgnoredTarget(*rayHit.object)) {
        best = {true, rayHit.distance, rayHit.point, rayHit.normal};
    }

    // Colliderを付けていないモデル（置いただけの像など）にも当たるよう、外接箱と交差を調べる。
    for (const auto& object : scene->GetGameObjects()) {
        if (object.get() == GetOwner() || !object->IsActiveInHierarchy() || IsIgnoredTarget(*object) ||
            (shooter_ != 0 && BelongsTo(*object, shooter_))) {
            continue;
        }
        const auto* renderer = object->GetComponent<ModelRendererComponent>();
        if (renderer == nullptr || !renderer->IsEnabled() || renderer->GetModel() == nullptr ||
            !renderer->GetModel()->HasBounds() ||
            renderer->GetRenderOrder() == RendererComponent::kSkyRenderOrder) {
            continue;
        }
        // 弾をモデルの中の座標へ移し、軸に沿った箱とのスラブ判定をする。
        const Matrix4x4 world = object->GetTransform().GetWorldMatrix();
        const Matrix4x4 inverse = Inverse(world);
        const Vector3 localFrom = Transform(from, inverse);
        const Vector3 localTo = Transform(from + direction_ * distance, inverse);
        const Vector3 localDirection = localTo - localFrom;
        const Vector3& minimum = renderer->GetModel()->GetBoundsMin();
        const Vector3& maximum = renderer->GetModel()->GetBoundsMax();
        float enter = 0.0f, exit = 1.0f;
        int enterAxis = -1;
        float enterSign = 0.0f;
        bool missed = false;
        const float starts[3] = {localFrom.x, localFrom.y, localFrom.z};
        const float steps[3] = {localDirection.x, localDirection.y, localDirection.z};
        const float lows[3] = {minimum.x, minimum.y, minimum.z};
        const float highs[3] = {maximum.x, maximum.y, maximum.z};
        for (int axis = 0; axis < 3 && !missed; ++axis) {
            if (std::abs(steps[axis]) < 1e-8f) {
                missed = starts[axis] < lows[axis] || starts[axis] > highs[axis];
                continue;
            }
            float t0 = (lows[axis] - starts[axis]) / steps[axis];
            float t1 = (highs[axis] - starts[axis]) / steps[axis];
            float sign = -1.0f;
            if (t0 > t1) {
                std::swap(t0, t1);
                sign = 1.0f;
            }
            if (t0 > enter) {
                enter = t0;
                enterAxis = axis;
                enterSign = sign;
            }
            exit = (std::min)(exit, t1);
            missed = enter > exit;
        }
        // 箱の中から撃った場合（enterAxis < 0）は当たりにしない。
        if (missed || enterAxis < 0) {
            continue;
        }
        const float hitDistance = enter * distance;
        if (best.found && hitDistance >= best.distance) {
            continue;
        }
        Vector3 localNormal{0.0f, 0.0f, 0.0f};
        (enterAxis == 0 ? localNormal.x : enterAxis == 1 ? localNormal.y : localNormal.z) = enterSign;
        // 法線は逆行列の転置で戻す（拡大率が軸ごとに違っても面に垂直なまま）。
        Vector3 worldNormal{
            localNormal.x * inverse.m[0][0] + localNormal.y * inverse.m[0][1] + localNormal.z * inverse.m[0][2],
            localNormal.x * inverse.m[1][0] + localNormal.y * inverse.m[1][1] + localNormal.z * inverse.m[1][2],
            localNormal.x * inverse.m[2][0] + localNormal.y * inverse.m[2][1] + localNormal.z * inverse.m[2][2]};
        if (worldNormal.Length() < 1e-5f) {
            worldNormal = direction_ * -1.0f;
        }
        worldNormal.Normalize();
        best = {true, hitDistance, from + direction_ * hitDistance, worldNormal};
    }
    return best;
}

void BulletComponent::Explode(const Hit& hit) {
    Scene* scene = GetOwner()->GetScene();
    // 目の前で当たったときは小さめに、遠くで当たったときは巨大にして、画面に収まる大きさにする。
    const float scale = std::clamp((travelled_ + hit.distance) / 70.0f, 0.3f, 1.2f);
    ExplosionActions::SpawnExplosion(*scene, hit.point + hit.normal * 0.05f, hit.normal, scale);
    scene->DestroyGameObject(*GetOwner());
}

void BulletComponent::Update(float deltaTime) {
    GameObject* owner = GetOwner();
    if (!begun_) {
        begun_ = true;
        particleDrawer_ = graphics_ != nullptr ? graphics_->GetParticleDrawer() : nullptr;
        if (AssetManager* assets = owner->GetScene()->GetAssetManager()) {
            std::string guid = assets->FindGuidByPath("Resources/Effects/Explosion/Spark.png");
            if (guid.empty()) {
                guid = assets->ImportTexture("Resources/Effects/Explosion/Spark.png");
            }
            texture_ = assets->LoadTexture(guid);
        }
    }
    if (deltaTime <= 0.0f) {
        return;
    }
    age_ += deltaTime;
    const Vector3 position = owner->GetTransform().GetWorldPosition();
    const float step = kSpeed * deltaTime;
    if (const Hit hit = Cast(position, step); hit.found) {
        Explode(hit);
        return;
    }
    const Vector3 next = position + direction_ * step;
    travelled_ += step;
    owner->GetTransform().SetPosition(next);
    trail_.insert(trail_.begin(), next);
    if (trail_.size() > kTrailLength) {
        trail_.pop_back();
    }
    if (age_ >= kLifetime) {
        owner->GetScene()->DestroyGameObject(*owner);
    }
}

void BulletComponent::Render() {
    if (particleDrawer_ == nullptr || texture_ < 0 || trail_.empty()) {
        return;
    }
    renderBuffer_.clear();
    // 先頭は白く大きく、後ろへ行くほど橙色で細くなる光の筋。
    for (size_t i = 0; i < trail_.size(); ++i) {
        const float k = static_cast<float>(i) / kTrailLength;
        const Vector3 from = trail_[i];
        const Vector3 to = i + 1 < trail_.size() ? trail_[i + 1] : from;
        for (int j = 0; j < 3; ++j) {
            ParticleRenderData data;
            const float t = j / 3.0f;
            data.position = from + (to - from) * t;
            const float size = 0.55f * (1.0f - k) + 0.08f;
            data.size = {size, size};
            data.color = {1.0f, 0.9f - 0.5f * k, 0.6f - 0.5f * k, 1.0f - k};
            renderBuffer_.push_back(data);
        }
    }
    ParticleRenderData glow;
    glow.position = trail_.front();
    glow.size = {1.6f, 1.6f};
    glow.color = {1.0f, 0.75f, 0.4f, 0.8f};
    renderBuffer_.push_back(glow);
    particleDrawer_->Draw(renderBuffer_, texture_, BlendMode::Add);
}
