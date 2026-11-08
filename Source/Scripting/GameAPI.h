#pragma once
class VisualScriptComponent;
#include "GameObject.h"
#include "GameSave.h"
#include "Scene.h"
#include "InputManager.h"
#include "ScriptProperties.h"
#include "SceneNavigator.h"
#include "UITextAppearance.h"
#include <source_location>

class AudioManager;
class ShaderManager;
class CharacterMotorComponent;
namespace EngineAPI {
class NativeScriptComponent;
// Main simulation thread API, backed by the same scene/components as Visual Script.
class GameContext {
public:
    GameContext(GameObject& owner, InputManager* input, ScriptProperties& properties, NativeScriptComponent* native = nullptr)
        : owner_(owner), input_(input), properties_(properties), native_(native) {}
    // Marks a declared C++ flow node. It records diagnostics without executing graph logic.
    bool Trace(const std::string& node, const std::source_location& source = std::source_location::current()) const;
    GameObject& Self() const { return owner_; }
    Scene& World() const { return *owner_.GetScene(); }
    TransformComponent& Transform() const { return owner_.GetTransform(); }
    InputManager* Input() const { return input_; }
    ScriptProperties& Properties() const { return properties_; }
    template<class T> T* Component() const { return owner_.GetComponent<T>(); }
    GameObject* Find(const std::string& name) const { return World().FindGameObject(name); }
    GameObject* Resolve(ObjectReference ref) const { return World().FindGameObject(ref.id); }
    float ActionValue(const std::string& name, int player = 0) const { return input_ != nullptr ? input_->GetActionValue(name, player) : 0.0f; }
    bool ActionPressed(const std::string& name, int player = 0) const { return input_ != nullptr && input_->IsActionPressed(name, player); }
    bool ActionTriggered(const std::string& name, int player = 0) const { return input_ != nullptr && input_->IsActionTriggered(name, player); }
    bool ActionReleased(const std::string& name, int player = 0) const { return input_ != nullptr && input_->IsActionReleased(name, player); }
    bool Destroy(GameObject& target) const;
    GameObject* SpawnPrefab(const std::string& guid, const Vector3& position, std::string& error, GameObject* parent = nullptr) const;
    bool SendEvent(GameObject& target, const std::string& name, float value, std::string& error) const;
    bool Raycast(const Vector3& origin, const Vector3& direction, float distance, Scene::RaycastHit& hit,
        uint32_t layers = 0xFFFFFFFFu, bool triggers = false, bool ignoreSelf = true) const;
    CharacterMotorComponent* Character() const;
    VisualScriptComponent* StateMachine() const;
    SceneNavigator Scenes() const { return SceneNavigator(Session()); }
    GameSession& Session() const { return *World().GetGameSession(); }
    bool ChangeScene(const std::string& path, std::string& error) const { return Session().RequestScene(path, error); }
    bool Save(const std::string& slot, std::string& error) const { return GameSave::Save(World(), slot, error); }
    bool Load(const std::string& slot, std::string& error) const { return GameSave::Load(World(), slot, error); }
    // 0 pauses. UI and transitions keep running in real time.
    void SetTimeScale(float scale) const { Session().SetTimeScale(scale); }
    void HitStop(float scale, float realSeconds) const { Session().HoldTimeScale(scale, realSeconds); }
    bool IsGamePaused() const { return Session().IsGamePaused(); }
    float UnscaledDelta() const { return Session().unscaledDelta; }
    AudioManager* Audio() const { return World().GetAudioManager(); }
    ShaderManager* Shaders() const { return World().GetShaderManager(); }
    bool SetText(GameObject& target, const std::string& text) const;
    bool SetTextAppearance(GameObject& target,const UITextAppearance& appearance,std::string& error) const;
    bool SetTextColor(GameObject& target,const Vector4& color,std::string& error) const;
    bool SetTextFont(GameObject& target,const std::string& fontGuid,std::string& error,int weight=400,bool italic=false) const;
    bool SetTextOutline(GameObject& target,bool enabled,const Vector4& color,float width,std::string& error) const;
    bool SetTextShadow(GameObject& target,bool enabled,const Vector4& color,const Vector3& offset,float softness,std::string& error) const;
    bool SetGauge(GameObject& target, float value, float maximum) const;
    bool SetUIVisible(GameObject& target, bool visible) const;
private:
    GameObject& owner_;
    InputManager* input_;
    ScriptProperties& properties_;
    NativeScriptComponent* native_ = nullptr;
};
}
