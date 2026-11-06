#include "EngineAPI.h"

// User code: duplicate this file, change the type/registration ID, add it to
// the VS project and rebuild. It is attached explicitly from the Inspector.
namespace {
class ExamplePlayerScript final : public EngineAPI::ScriptBehaviour {
public:
    void Update(EngineAPI::GameContext& game, float deltaTime) override {
        game.Trace("example.move");
        const float speed = game.Properties().Get<float>("Speed", 3.0f);
        game.Transform().Translate({game.ActionValue("MoveX") * speed * deltaTime, 0,
            game.ActionValue("MoveY") * speed * deltaTime});
        if (game.ActionTriggered("Jump")) {
            game.Trace("example.jump");
            if (auto* body = game.Component<RigidbodyComponent>(); body != nullptr && body->IsGrounded()) {
                game.Trace("example.impulse");
                const float strength = game.Properties().Get<float>("JumpImpulse", 5.0f);
                body->AddImpulse({0, strength, 0});
            }
        }
    }
};
EngineAPI::ScriptProperties Defaults() {
    EngineAPI::ScriptProperties properties;
    properties.Set("Speed", 3.0f);
    properties.Set("JumpImpulse", 5.0f);
    return properties;
}
EngineAPI::NativeScriptFlow Flow() {
    EngineAPI::NativeScriptFlow flow; flow.sourceFile = "Source/Scripting/ExamplePlayerScript.cpp";
    EngineAPI::NativeFlowSection section{"player","移動・ジャンプ",{}, {}};
    section.nodes = {
        {"Update","毎フレーム","C++更新イベント","Update","イベント",0,0},
        {"example.move","入力から移動","MoveX/MoveYとSpeedを使ってXZ平面を移動","Update","移動",340,0},
        {"example.jump","ジャンプ入力","Jumpが押された瞬間に接地状態を確認","Update","入力",680,0},
        {"example.impulse","上向きの力","接地したRigidbodyへJumpImpulseを加える","Update","物理",1020,0}
    };
    section.links = {{"Update","example.move",""},{"example.move","example.jump","Jump入力"},{"example.jump","example.impulse","接地中"}};
    flow.sections.push_back(std::move(section)); return flow;
}
[[maybe_unused]] const bool registered = EngineAPI::ScriptRegistry::Register<ExamplePlayerScript>(
    "Example.Player", "サンプル: C++プレイヤー", Defaults(), Flow());
}
