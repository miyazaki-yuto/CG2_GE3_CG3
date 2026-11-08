#include "Editor.h"

#include "ColliderComponent.h"
#include "ModelRendererComponent.h"
#include "GameObject.h"
#include "Scene.h"
#include "AssetManager.h"

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"

#include <iterator>

void Editor::DrawColliderInspector(ColliderComponent& collider) {
    auto& scene = *collider.GetOwner()->GetScene();
    const auto oldType = collider.GetColliderType();
    const auto oldCenter = collider.GetCenterOffset();
    const auto oldExtents = collider.GetHalfExtents();
    const float oldRadius = collider.GetRadius(), oldHeight = collider.GetHeight();
    const bool oldTrigger = collider.IsTrigger(), oldDebug = collider.IsDebugDrawEnabled();
    const auto record = [&](bool changed) {
        const auto type = collider.GetColliderType();
        const auto center = collider.GetCenterOffset(), extents = collider.GetHalfExtents();
        const float radius = collider.GetRadius(), height = collider.GetHeight();
        const bool trigger = collider.IsTrigger(), debug = collider.IsDebugDrawEnabled();
        const auto restore = [&](auto t, auto c, auto e, float r, float h, bool tr, bool d) {
            collider.SetColliderType(t);
            collider.SetCenterOffset(c);
            collider.SetHalfExtents(e);
            collider.SetRadius(r);
            collider.SetHeight(h);
            collider.SetTrigger(tr);
            collider.SetDebugDrawEnabled(d);
        };
        TrackControllerEdit(
            collider, changed,
            [&] {
                restore(oldType, oldCenter, oldExtents, oldRadius, oldHeight, oldTrigger, oldDebug);
            },
            [&] { restore(type, center, extents, radius, height, trigger, debug); });
    };
    ImGui::BeginDisabled(isPlaying_ || scene.HasPendingDebugFrame());
    const char* colliderTypes[] = {"Sphere", "AABB", "OBB", "Mesh (静的地形)",
                                   "Capsule (キャラクター)"};
    int colliderType = static_cast<int>(collider.GetColliderType());
    if (ImGui::Combo(
            "形状###ColliderType",
            &colliderType,
            colliderTypes,
            static_cast<int>(std::size(colliderTypes)))) {
        const auto requested = static_cast<ColliderComponent::ColliderType>(colliderType);
        if (requested == ColliderComponent::ColliderType::Mesh &&
            collider.GetMeshTriangles().empty()) {
            auto* owner = collider.GetOwner();
            auto* model = owner ? owner->GetComponent<ModelRendererComponent>() : nullptr;
            auto* assets =
                owner && owner->GetScene() ? owner->GetScene()->GetAssetManager() : nullptr;
            std::string error;
            if (!model || !assets)
                lastMessage_ = "先に同じオブジェクトへモデルを割り当ててください。";
            else if (!collider.LoadStaticMesh(assets->GetAssetPath(model->GetModelGuid()), error))
                lastMessage_ = error;
            else
                lastMessage_ =
                    "モデル表面の地形判定を作成しました。シーン／Prefabを保存してください。";
        } else
            collider.SetColliderType(requested);
    }

    record(collider.GetColliderType() != oldType);
    Vector3 center = collider.GetCenterOffset();
    if (ImGui::DragFloat3(
            "中心オフセット###ColliderCenter",
            &center.x,
            0.02f)) {
        collider.SetCenterOffset(center);
    }
    record(collider.GetCenterOffset().x != oldCenter.x ||
           collider.GetCenterOffset().y != oldCenter.y ||
           collider.GetCenterOffset().z != oldCenter.z);
    if (collider.GetColliderType() == ColliderComponent::ColliderType::Mesh) {
        ImGui::Text("三角形: %zu", collider.GetMeshTriangles().size());
        auto* owner = collider.GetOwner();
        auto* model = owner ? owner->GetComponent<ModelRendererComponent>() : nullptr;
        auto* assets = owner && owner->GetScene() ? owner->GetScene()->GetAssetManager() : nullptr;
        ImGui::BeginDisabled(!model || !assets);
        if (ImGui::Button("モデルから地形判定を作成／更新###BuildMeshCollider")) {
            std::string error;
            const auto path = assets->GetAssetPath(model->GetModelGuid());
            lastMessage_ =
                collider.LoadStaticMesh(path, error)
                    ? "モデル表面の地形判定を作成しました。シーン／Prefabを保存してください。"
                    : error;
        }
        ImGui::EndDisabled();
        ImGui::TextWrapped("静的な地形用。モデル変更後は作成／更新してください。");
    } else if (collider.GetColliderType() == ColliderComponent::ColliderType::Capsule) {
        float radius = collider.GetRadius(), height = collider.GetHeight();
        const bool radiusChanged =
            ImGui::DragFloat("半径###CapsuleRadius", &radius, .01f, .001f, 1000);
        if (radiusChanged)
            collider.SetRadius(radius);
        record(radiusChanged);
        const bool heightChanged =
            ImGui::DragFloat("全高###CapsuleHeight", &height, .01f, 2 * radius, 1000);
        if (heightChanged)
            collider.SetHeight(height);
        record(heightChanged);
        DrawPrefabPropertyActions(*collider.GetOwner(), collider.GetPrefabComponentId(), "height");
        ImGui::TextWrapped("Y軸に直立した判定です。足元原点なら中心Yを全高の半分にします。");
    } else if (collider.GetColliderType() == ColliderComponent::ColliderType::Sphere) {
        float radius = collider.GetRadius();
        if (ImGui::DragFloat(
                "半径###ColliderRadius", &radius, 0.02f, 0.001f, 10000.0f)) {
            collider.SetRadius(radius);
        }
        DrawPrefabPropertyActions(*collider.GetOwner(),collider.GetPrefabComponentId(),"radius");
    } else {
        Vector3 halfExtents = collider.GetHalfExtents();
        if (ImGui::DragFloat3(
                "半分サイズ###ColliderHalfExtents",
                &halfExtents.x,
                0.02f,
                0.001f,
                10000.0f)) {
            collider.SetHalfExtents(halfExtents);
        }
    }

    {
        std::array<char, 64> name{};
        const auto& current = collider.GetColliderName();
        std::copy_n(current.data(), (std::min)(current.size(), name.size() - 1), name.data());
        if (ImGui::InputText("判定名###ColliderName", name.data(), name.size())) {
            collider.SetColliderName(name.data());
        }
        ImGui::SetItemTooltip("同じオブジェクトに複数のコライダーを付けた時に区別する名前です。衝突イベントで絞り込めます。");
    }
    bool trigger = collider.IsTrigger();
    if (ImGui::Checkbox("トリガー###ColliderTrigger", &trigger)) {
        collider.SetTrigger(trigger);
    }
    DrawPrefabPropertyActions(*collider.GetOwner(),collider.GetPrefabComponentId(),"trigger");
    bool debugDraw = collider.IsDebugDrawEnabled();
    if (ImGui::Checkbox(
            "デバッグ表示###ColliderDebugDraw", &debugDraw)) {
        collider.SetDebugDrawEnabled(debugDraw);
    }
    ImGui::EndDisabled();
    ImGui::TextColored(
        collider.IsColliding()
            ? ImVec4(1.0f, 0.2f, 0.1f, 1.0f)
            : ImVec4(0.2f, 1.0f, 0.35f, 1.0f),
        collider.IsColliding() ? "衝突中" : "非衝突");
}
#endif
