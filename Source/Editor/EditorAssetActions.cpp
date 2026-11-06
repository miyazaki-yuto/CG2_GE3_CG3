#include "EditorAssetActions.h"
#include "AssetCatalog.h"
#include "Scene.h"
#include "PrefabManager.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "SpriteRendererComponent.h"
#include "PrimitiveRendererComponent.h"
#include "ParticleEmitterComponent.h"
#include "UIElementComponent.h"
#include "VisualScriptComponent.h"
#include "TransformComponent.h"
#include <exception>
AssetType EditorAssetActions::RequiredType(Target t) {
    if (t == Target::MaterialAsset)
        return AssetType::Material;
    if (t == Target::Model)
        return AssetType::Model;
    if (t == Target::Script)
        return AssetType::VisualScript;
    if (t == Target::Font)
        return AssetType::Font;
    return AssetType::Texture;
}
bool EditorAssetActions::CanUse(AssetType type, Target target) {
    return target == Target::Create ? (type == AssetType::Model || type == AssetType::Prefab)
                                    : type == RequiredType(target);
}
bool EditorAssetActions::Execute(Scene& scene, AssetManager& assets, PrefabManager* prefabs,
                                 const Request& request, int defaultTexture,
                                 const std::string& defaultTextureGuid, uint64_t& created,
                                 std::string& error) {
    created = 0;
    if (scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame()) {
        error = "再生・ノード停止中はアセットを割り当てできません。";
        return false;
    }
    const auto* record = assets.FindAsset(request.guid);
    if (!record || !CanUse(record->type, request.target)) {
        error = "この欄に対応しないアセットです。";
        return false;
    }
    const auto type = record->type;
    const auto path = record->filePath;
    try {
        if (request.target == Target::Create) {
            auto* parent = request.parent ? scene.FindGameObject(request.parent) : nullptr;
            if (request.parent && !parent) {
                error = "配置先が削除されています。";
                return false;
            }
            GameObject* object = nullptr;
            if (type == AssetType::Prefab) {
                if (!prefabs) {
                    error = "PrefabManagerが必要です。";
                    return false;
                }
                object = prefabs->Instantiate(scene, request.guid, parent, error);
                if (!object)
                    return false;
            } else {
                auto model = assets.LoadModel(request.guid, false, &error);
                if (!model)
                    return false;
                auto& value =
                    scene.CreateGameObject(AssetPaths::Text(AssetPaths::From(path).stem()));
                object = &value;
                value.AddComponent<ModelRendererComponent>(std::move(model), defaultTexture,
                                                           request.guid, defaultTextureGuid);
                if (parent)
                    value.SetParent(parent, false);
            }
            if (request.atWorldPosition) {
                auto position = request.position;
                if (parent)
                    position =
                        Transform(position, Inverse(parent->GetTransform().GetWorldMatrix()));
                object->GetTransform().SetLocalPosition(position);
            }
            created = object->GetId();
            error.clear();
            return true;
        }
        auto* object = scene.FindGameObject(request.object);
        if (!object || object->IsPendingDestroy()) {
            error = "割り当て先が削除されています。";
            return false;
        }
        Component* component = nullptr;
        for (const auto& item : object->GetComponents())
            if (item->GetPrefabComponentId() == request.component) {
                component = item.get();
                break;
            }
        if (!component) {
            error = "割り当て先のコンポーネントが変わりました。";
            return false;
        }
        if (request.target == Target::MaterialAsset) {
            auto* renderer = dynamic_cast<ModelRendererComponent*>(component);
            if (!renderer || !renderer->GetModel() ||
                request.material >= renderer->GetModel()->GetMaterialCount()) {
                error = "対象の材質スロットがありません。";
                return false;
            }
            if (!request.slotName.empty() &&
                renderer->GetModel()->GetMaterial(request.material)->name != request.slotName) {
                error = "割り当て先のモデル・材質スロットが変わりました。";
                return false;
            }
            auto material = assets.LoadMaterial(request.guid, &error);
            if (!material || !error.empty())
                return false;
            renderer->SetShaderMaterial(request.material, std::move(material));
        } else if (request.target == Target::Script) {
            auto* target = dynamic_cast<VisualScriptComponent*>(component);
            if (!target) {
                error = "Visual Scriptの欄にドロップしてください。";
                return false;
            }
            VisualScriptComponent staged(nullptr, path);
            staged.SetAssetManager(&assets);
            staged.SetScriptGuid(request.guid);
            if (!staged.LoadGraph()) {
                error = staged.GetLastError();
                return false;
            }
            auto state = staged.CaptureAuthoringState();
            state.parameters = target->GetParameterState();
            state.objectReferences = target->GetObjectReferences();
            if (!target->RestoreAuthoringState(state)) {
                error = target->GetLastError();
                return false;
            }
        } else if (request.target == Target::Font) {
            auto* ui = dynamic_cast<UIElementComponent*>(component);
            if (!ui) {
                error = "UIフォントの欄にドロップしてください。";
                return false;
            }
            ui->textAppearance.fontGuid = request.guid;
        } else if (request.target == Target::Model) {
            auto* renderer = dynamic_cast<ModelRendererComponent*>(component);
            if (!renderer) {
                error = "モデルの欄にドロップしてください。";
                return false;
            }
            const bool sky = renderer->GetModel() && renderer->GetModel()->IsSkySphere();
            auto model = assets.LoadModel(request.guid, sky, &error);
            if (!model)
                return false;
            renderer->SetModel(std::move(model), request.guid);
        } else {
            auto* model = dynamic_cast<ModelRendererComponent*>(component);
            auto* sprite = dynamic_cast<SpriteRendererComponent*>(component);
            auto* primitive = dynamic_cast<PrimitiveRendererComponent*>(component);
            auto* particle = dynamic_cast<ParticleEmitterComponent*>(component);
            const bool material = request.target == Target::MaterialTexture ||
                                  request.target == Target::NormalTexture;
            if (material && (!model || !model->GetModel() ||
                             request.material >= model->GetModel()->GetMaterialCount())) {
                error = "対象のマテリアルが変わりました。";
                return false;
            }
            if (request.target == Target::FallbackTexture && !model) {
                error = "代替テクスチャの欄にドロップしてください。";
                return false;
            }
            if (request.target == Target::ParticleTexture && !particle) {
                error = "パーティクル画像の欄にドロップしてください。";
                return false;
            }
            if (request.target == Target::Texture && !sprite && !primitive) {
                error = "テクスチャの欄にドロップしてください。";
                return false;
            }
            const int handle = request.target == Target::NormalTexture
                                   ? assets.LoadLinearTexture(request.guid, &error)
                                   : assets.LoadTexture(request.guid, &error);
            if (handle < 0)
                return false;
            switch (request.target) {
            case Target::FallbackTexture:
                model->SetFallbackTextureAsset(handle, request.guid);
                break;
            case Target::MaterialTexture:
                model->SetMaterialTextureAsset(request.material, handle, request.guid);
                break;
            case Target::NormalTexture:
                model->SetMaterialNormalTextureAsset(request.material, handle, request.guid);
                break;
            case Target::ParticleTexture:
                particle->SetTextureAsset(handle, request.guid);
                break;
            case Target::Texture:
                if (sprite)
                    sprite->SetTextureAsset(handle, request.guid);
                else
                    primitive->SetTextureAsset(handle, request.guid);
                break;
            default:
                break;
            }
        }
        error.clear();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}
