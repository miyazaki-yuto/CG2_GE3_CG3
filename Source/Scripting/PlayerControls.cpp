#include "PlayerControls.h"
#include "EngineAPI.h"
#include "CameraComponent.h"
#include "CharacterMotorComponent.h"
#include "PlayerCameraRig.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace PlayerControls {
const char* Name(Kind kind) {
    switch (kind) {
    case Kind::TopDown2D:
        return "2D 見下ろし移動";
    case Kind::Platformer2D:
        return "2D 横スクロール・ジャンプ";
    case Kind::Movement3D:
        return "3D 移動・ジャンプ";
    case Kind::FirstPerson3D:
        return "3D 一人称・マウス視点";
    }
    return "操作";
}
const char* ScriptId(Kind kind) {
    switch (kind) {
    case Kind::TopDown2D:
        return "Builtin.Controls.TopDown2D";
    case Kind::Platformer2D:
        return "Builtin.Controls.Platformer2D";
    case Kind::Movement3D:
        return "Builtin.Controls.Movement3D";
    case Kind::FirstPerson3D:
        return "Builtin.Controls.FirstPerson3D";
    }
    return "";
}

EngineAPI::ScriptProperties Defaults(Kind kind) {
    EngineAPI::ScriptProperties values;
    values.Set("自動入力", true);
    values.Set("自動移動", true);
    values.Set("自動ジャンプ", true);
    values.Set("自動ダッシュ", true);
    values.Set("横移動アクション", "MoveX");
    if (kind != Kind::Platformer2D)
        values.Set("縦移動アクション", "MoveY");
    if (kind != Kind::TopDown2D)
        values.Set("ジャンプアクション", "Jump");
    values.Set("走行アクション", "Sprint");
    values.Set("ダッシュアクション", "Dash");
    return values;
}
bool Upgrade(GameObject& owner, EngineAPI::NativeScriptComponent& script) {
    int kind = -1;
    for (int i = 0; i < 4; ++i)
        if (script.GetScriptType() == ScriptId(static_cast<Kind>(i)))
            kind = i;
    if (kind < 0)
        return false;
    if (owner.GetComponent<CharacterMotorComponent>())
        return true;
    const auto& p = script.GetProperties();
    auto* motor = owner.AddComponent<CharacterMotorComponent>();
    motor->settings.speed = p.Get<float>("移動速度", 5);
    motor->settings.jumpSpeed = p.Get<float>("ジャンプ速度", 6);
    motor->settings.plane = kind < 2 ? 0 : 1;
    motor->settings.horizontalOnly = kind == 1;
    motor->settings.jumpEnabled = kind != 0;
    motor->settings.acceleration = motor->settings.deceleration = 0;
    motor->settings.airControl = 1;
    motor->settings.runMultiplier = 1;
    motor->settings.variableJump = false;
    motor->settings.coyoteTime = motor->settings.jumpBuffer = 0;
    motor->settings.fallGravity = 1;
    motor->settings.dashEnabled = false;
    motor->settings.reference = kind == 3 ? 1 : 0;
    const auto camera = p.Get<EngineAPI::ObjectReference>("カメラ").id;
    if (camera && p.Get<bool>("カメラを使用", true) && !owner.GetComponent<PlayerCameraRig>()) {
        auto* rig = owner.AddComponent<PlayerCameraRig>();
        rig->targetId = owner.GetId();
        rig->cameraId = camera;
        rig->visualId = p.Get<EngineAPI::ObjectReference>("外見").id;
        rig->settings.mode = kind;
        rig->settings.avoidObstacles = false;
        rig->settings.minPitch = -1.48f;
        rig->settings.maxPitch = 1.48f;
        if (auto* cameraObject = owner.GetScene()->FindGameObject(camera))
            if (auto* c = cameraObject->GetComponent<CameraComponent>())
                rig->settings.fov = c->GetFovY();
        rig->settings.sharpness = 0;
        rig->settings.lookAhead = 0;
        rig->settings.distance = kind < 2 ? 18.f : 7.28f;
        rig->settings.lockPointer = kind == 3;
        rig->settings.sensitivity = p.Get<float>("マウス感度", .0025f);
        rig->settings.stickSpeed = p.Get<float>("スティック視点速度", 2.2f);
        rig->settings.invertY = p.Get<bool>("上下反転", false);
    }
    return true;
}
namespace {
using namespace EngineAPI;
template <Kind kind> class Controller final : public ScriptBehaviour {
    bool legacy_ = false;

  public:
    void Start(GameContext& game) override {
        legacy_ = game.Component<CharacterMotorComponent>() == nullptr;
        if (legacy_) {
            auto* native = game.Component<NativeScriptComponent>();
            if (native)
                Upgrade(game.Self(), *native);
        }
    }
    void OnEnable(GameContext& game) override {
        if (legacy_)
            if (auto* rig = game.Component<PlayerCameraRig>())
                rig->SetEnabled(true);
    }
    void OnDisable(GameContext& game) override {
        if (auto* rig = game.Component<PlayerCameraRig>()) {
            rig->ReleasePointer();
            if (legacy_)
                rig->SetEnabled(false);
        }
    }
    void OnDestroy(GameContext& game) override {
        if (auto* rig = game.Component<PlayerCameraRig>())
            rig->ReleasePointer();
    }
    void Update(GameContext& game, float dt) override {
        auto* motor = game.Component<CharacterMotorComponent>();
        auto* input = game.Input();
        if (!motor || !input || dt <= 0 || !std::isfinite(dt))
            return;
        if (legacy_) {
            motor->settings.speed = game.Properties().Get<float>("移動速度", 5);
            motor->settings.jumpSpeed = game.Properties().Get<float>("ジャンプ速度", 6);
        }
        if (!game.Properties().Get<bool>("自動入力", true))
            return;
        bool active = true;
        if (auto* rig = game.Component<PlayerCameraRig>()) {
            game.Trace("controls.look");
            active = rig->ReadLook(*input, dt);
        }
        if (!active) {
            motor->SetJumpHeld(false, CharacterMotorComponent::InputSource::Automatic);
            return;
        }
        const float x =
            game.ActionValue(game.Properties().Get<std::string>("横移動アクション", "MoveX"));
        const float y =
            motor->settings.horizontalOnly
                ? 0
                : game.ActionValue(game.Properties().Get<std::string>("縦移動アクション", "MoveY"));
        game.Trace("controls.move");
        if (game.Properties().Get<bool>("自動移動", true))
            motor->SubmitMove(
                motor->settings.plane == 0 ? Vector3{x, y, 0} : Vector3{x, 0, y},
                game.ActionPressed(game.Properties().Get<std::string>("走行アクション", "Sprint")),
                CharacterMotorComponent::InputSource::Automatic);
        const auto jump = game.Properties().Get<std::string>("ジャンプアクション", "Jump");
        if (game.Properties().Get<bool>("自動ジャンプ", true))
            motor->SetJumpHeld(game.ActionPressed(jump),
                               CharacterMotorComponent::InputSource::Automatic);
        if (game.Properties().Get<bool>("自動ジャンプ", true) && motor->settings.jumpEnabled &&
            game.ActionTriggered(jump)) {
            game.Trace("controls.jump");
            motor->RequestJump(true, CharacterMotorComponent::InputSource::Automatic);
        }
        if (game.Properties().Get<bool>("自動ダッシュ", true) &&
            game.ActionTriggered(game.Properties().Get<std::string>("ダッシュアクション", "Dash")))
            motor->RequestDash();
    }
};
NativeScriptFlow Flow(Kind kind) {
    NativeScriptFlow flow;
    flow.sourceFile = "Source/Scripting/PlayerControls.cpp";
    NativeFlowSection section{"controller", Name(kind), {}, {}};
    section.nodes = {
        {"Start", "カメラを準備", "実行用シーンのカメラを切り替えます", "Start", "イベント", 0, 0},
        {"Update", "毎フレーム", "入力アクションから操作します", "Update", "イベント", 0, 280},
        {"controls.look", "視点操作", "マウスと右スティック。上下角度を制限", "Update", "入力", 320,
         280},
        {"controls.move", "移動", "共通移動へ入力を送信。物理処理はスクリプトの後にまとめて実行",
         "Update", "移動", 640, 280},
        {"controls.jump", "ジャンプ", "共通移動へジャンプ要求を送信。受付・接地・回数はMotorが判定",
         "Update", "物理", 960, 280},
        {"OnDisable", "操作を終了", "ポインターと以前のカメラを復元", "OnDisable", "イベント", 0,
         560}};
    section.links = {{"Update", "controls.look", "一人称"},
                     {"controls.look", "controls.move", ""},
                     {"Update", "controls.move", "2D / 3D"},
                     {"controls.move", "controls.jump", "接地・Jump"}};
    flow.sections.push_back(std::move(section));
    return flow;
}
template <Kind kind> bool Register() {
    return ScriptRegistry::Register<Controller<kind>>(ScriptId(kind), Name(kind), Defaults(kind),
                                                      Flow(kind));
}
[[maybe_unused]] const bool registered =
    Register<Kind::TopDown2D>() && Register<Kind::Platformer2D>() && Register<Kind::Movement3D>() &&
    Register<Kind::FirstPerson3D>();
} // namespace
} // namespace PlayerControls
