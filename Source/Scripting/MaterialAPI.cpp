#include "MaterialAPI.h"
#include "GameObject.h"
#include "ModelRendererComponent.h"
#include "Material.h"
#include "Scene.h"
#include "AssetManager.h"
namespace {
ModelRendererComponent* Renderer(GameObject& object, uint32_t slot, std::string& error) {
    auto* r = object.GetComponent<ModelRendererComponent>();
    if (object.IsPendingDestroy() || !r || !r->IsEnabled() || !r->GetModel() ||
        slot >= r->GetModel()->GetMaterialCount()) {
        error = "対象の有効なModel Rendererと材質スロットが必要です。";
        return nullptr;
    }
    return r;
}
} // namespace
bool EngineAPI::Materials::ResolveSlot(GameObject& object, uint32_t index, const std::string& name,
                                       uint32_t& slot, std::string& error) {
    auto* r = object.GetComponent<ModelRendererComponent>();
    if (!r || !r->GetModel()) {
        error = "モデルが必要です。";
        return false;
    }
    if (!name.empty()) {
        int i = r->GetModel()->FindMaterialIndex(name);
        if (i < 0) {
            error = "材質スロットがありません: " + name;
            return false;
        }
        slot = static_cast<uint32_t>(i);
    } else
        slot = index;
    if (!Renderer(object, slot, error))
        return false;
    error.clear();
    return true;
}
bool EngineAPI::Materials::Assign(GameObject& object, uint32_t slot, const std::string& guid,
                                  std::string& error) {
    auto* r = Renderer(object, slot, error);
    auto* assets = object.GetScene() ? object.GetScene()->GetAssetManager() : nullptr;
    if (!r || !assets) {
        if (error.empty())
            error = "AssetManagerが必要です。";
        return false;
    }
    auto m = assets->LoadMaterial(guid, &error);
    if (!m || !error.empty())
        return false;
    r->SetRuntimeMaterial(slot, std::move(m));
    return true;
}
bool EngineAPI::Materials::Get(GameObject& object, uint32_t slot, const std::string& parameter,
                               ShaderParameterValue& value, std::string& error) {
    auto* r = Renderer(object, slot, error);
    if (!r)
        return false;
    auto m = r->GetShaderMaterial(slot);
    const auto* p = m ? m->FindParameter(parameter) : nullptr;
    if (!p) {
        error = "材質の項目が見つかりません: " + parameter;
        return false;
    }
    value = *p;
    error.clear();
    return true;
}
bool EngineAPI::Materials::Set(GameObject& object, uint32_t slot, const std::string& parameter,
                               const ShaderParameterValue& value, std::string& error) {
    auto* r = Renderer(object, slot, error);
    return r && r->SetRuntimeParameter(slot, parameter, value, error);
}
bool EngineAPI::Materials::SetImage(GameObject& object, uint32_t slot, const std::string& parameter,
                                    const std::string& image, bool srgb, std::string& error) {
    auto* r = Renderer(object, slot, error);
    auto* assets = object.GetScene() ? object.GetScene()->GetAssetManager() : nullptr;
    const auto* a = assets ? assets->FindAsset(image) : nullptr;
    if (!r)
        return false;
    if (!image.empty() && (!a || a->type != AssetType::Texture)) {
        error = "画像アセットが見つかりません。";
        return false;
    }
    if (!image.empty() &&
        (srgb ? assets->LoadTexture(image, &error) : assets->LoadLinearTexture(image, &error)) < 0)
        return false;
    return r->SetRuntimeImage(slot, parameter, image, srgb, error);
}
bool EngineAPI::Materials::Preload(GameObject& object, const std::string& guid,
                                   std::string& error) {
    auto* assets = object.GetScene() ? object.GetScene()->GetAssetManager() : nullptr;
    if (!assets) {
        error = "AssetManagerが必要です。";
        return false;
    }
    auto material = assets->LoadMaterial(guid, &error);
    if (!material || !error.empty())
        return false;
    auto values = material->CaptureEffective();
    for (const auto& [id, t] : values.textures) {
        (void)id;
        if (!t.guid.empty() && (t.srgb ? assets->LoadTexture(t.guid, &error)
                                       : assets->LoadLinearTexture(t.guid, &error)) < 0)
            return false;
    }
    return true;
}
bool EngineAPI::Materials::Reset(GameObject& object, uint32_t slot, const std::string& parameter,
                                 std::string& error) {
    auto* r = Renderer(object, slot, error);
    if (!r)
        return false;
    const bool reset = parameter.empty() ? r->ResetRuntimeMaterial(slot)
                                         : r->ResetRuntimeParameter(slot, parameter, error);
    if (reset)
        error.clear();
    return reset;
}
uint64_t EngineAPI::Materials::Tween(GameObject& object, uint32_t slot,
                                     const std::string& parameter, const ShaderParameterValue& from,
                                     const ShaderParameterValue& to, float seconds, int easing,
                                     std::string& error) {
    auto* r = Renderer(object, slot, error);
    return r ? r->TweenMaterial(slot, parameter, from, to, seconds, easing, error) : 0;
}
