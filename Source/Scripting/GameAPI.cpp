#include "VisualScriptComponent.h"
#include "GameAPI.h"
#include "CharacterMotorComponent.h"
#include "NativeScriptComponent.h"
#include "PrefabManager.h"
#include "UIElementComponent.h"
#include "AssetManager.h"
#include <cmath>
#include <algorithm>

namespace EngineAPI {
VisualScriptComponent* GameContext::StateMachine() const {
    return owner_.GetComponent<VisualScriptComponent>();
}
CharacterMotorComponent* GameContext::Character()const{return owner_.GetComponent<CharacterMotorComponent>();}
bool GameContext::Trace(const std::string& node, const std::source_location& source) const {
    return native_ != nullptr && native_->TraceFlowNode(node, source.file_name(), source.line());
}
bool GameContext::Destroy(GameObject& target) const {
    if (target.GetScene() != &World() || target.IsPendingDestroy()) { return false; }
    World().DestroyGameObject(target); return true;
}
GameObject* GameContext::SpawnPrefab(const std::string& guid, const Vector3& position, std::string& error, GameObject* parent) const {
    if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
        (parent != nullptr && (parent->GetScene() != &World() || parent->IsPendingDestroy()))) { error = "Invalid prefab position/parent."; return nullptr; }
    auto* manager = World().GetPrefabManager();
    if (manager == nullptr) { error = "PrefabManager is unavailable."; return nullptr; }
    auto* object = manager->Instantiate(World(), guid, parent, error);
    if (object != nullptr) { object->GetTransform().SetWorldPosition(position); error.clear(); }
    return object;
}
bool GameContext::SendEvent(GameObject& target, const std::string& name, float value, std::string& error) const {
    if (target.GetScene() != &World()) { error = "Target belongs to a different scene."; return false; }
    return World().QueueScriptEvent(target.GetId(), owner_.GetId(), name, value, error);
}
bool GameContext::Raycast(const Vector3& origin, const Vector3& direction, float distance, Scene::RaycastHit& hit, uint32_t layers, bool triggers, bool ignoreSelf) const {
    return World().Raycast(origin, direction, distance, hit, layers, triggers, ignoreSelf ? owner_.GetId() : 0);
}
bool GameContext::SetText(GameObject& target, const std::string& text) const {
    auto* ui = target.GetComponent<UIElementComponent>();
    if (target.GetScene() != &World() || target.IsPendingDestroy() || ui == nullptr || (ui->kind != UIElementComponent::Kind::Text && ui->kind != UIElementComponent::Kind::Button) || text.size() > 8192) { return false; }
    ui->text = text; return true;
}
namespace {
UIElementComponent* TextTarget(const GameContext& game,GameObject& target,std::string& error) {
    auto* ui=target.GetComponent<UIElementComponent>();
    if(target.GetScene()!=&game.World()||target.IsPendingDestroy()||ui==nullptr||(ui->kind!=UIElementComponent::Kind::Text&&ui->kind!=UIElementComponent::Kind::Button)) { error="対象にTextまたはButtonのゲームUIが必要です。";return nullptr; }return ui;
}
}
bool GameContext::SetTextAppearance(GameObject& target,const UITextAppearance& appearance,std::string& error) const {
    auto* ui=TextTarget(*this,target,error);if(ui==nullptr||!appearance.Validate(error)) { return false; }
    if(!appearance.fontGuid.empty()) { const auto* assets=World().GetAssetManager();const auto* asset=assets!=nullptr?assets->FindAsset(appearance.fontGuid):nullptr;
        if(asset==nullptr||asset->type!=AssetType::Font) { error="フォントGUIDを解決できません。";return false; }
    }
    ui->textAppearance=appearance;error.clear();return true;
}
bool GameContext::SetTextColor(GameObject& target,const Vector4& color,std::string& error) const {
    auto* ui=TextTarget(*this,target,error);if(ui==nullptr) { return false; }if(!UITextAppearance::ValidColor(color)) { error="文字色には0～1のRGBAを指定してください。";return false; }ui->textColor=color;error.clear();return true;
}
bool GameContext::SetTextFont(GameObject& target,const std::string& fontGuid,std::string& error,int weight,bool italic) const {
    auto* ui=TextTarget(*this,target,error);if(ui==nullptr) { return false; }auto appearance=ui->textAppearance;appearance.fontGuid=fontGuid;appearance.fontWeight=weight;appearance.italic=italic;return SetTextAppearance(target,appearance,error);
}
bool GameContext::SetTextOutline(GameObject& target,bool enabled,const Vector4& color,float width,std::string& error) const {
    auto* ui=TextTarget(*this,target,error);if(ui==nullptr) { return false; }auto appearance=ui->textAppearance;appearance.outlineEnabled=enabled;appearance.outlineColor=color;appearance.outlineWidth=width;return SetTextAppearance(target,appearance,error);
}
bool GameContext::SetTextShadow(GameObject& target,bool enabled,const Vector4& color,const Vector3& offset,float softness,std::string& error) const {
    auto* ui=TextTarget(*this,target,error);if(ui==nullptr) { return false; }if(!std::isfinite(offset.z)||offset.z!=0) { error="UIの影の位置には[x,y,0]を指定してください。";return false; }
    auto appearance=ui->textAppearance;appearance.shadowEnabled=enabled;appearance.shadowColor=color;appearance.shadowOffsetX=offset.x;appearance.shadowOffsetY=offset.y;appearance.shadowSoftness=softness;return SetTextAppearance(target,appearance,error);
}
bool GameContext::SetGauge(GameObject& target, float value, float maximum) const {
    auto* ui = target.GetComponent<UIElementComponent>();
    if (target.GetScene() != &World() || target.IsPendingDestroy() || ui == nullptr || ui->kind != UIElementComponent::Kind::Gauge || !std::isfinite(value) || !std::isfinite(maximum) || maximum <= 0) { return false; }
    ui->value = (std::clamp)(value, 0.0f, maximum); ui->maximum = maximum; return true;
}
bool GameContext::SetUIVisible(GameObject& target, bool visible) const {
    auto* ui = target.GetComponent<UIElementComponent>();
    if (target.GetScene() != &World() || target.IsPendingDestroy() || ui == nullptr) { return false; }
    ui->visible = visible; return true;
}
}
