#include "GameObject.h"
#include "Scene.h"
#include "NativeScriptComponent.h"
#include "VisualScriptComponent.h"
#include "CharacterMotorComponent.h"
#include "PlayerCameraRig.h"
#include "PlayerControlsGraph.h"
#include "VisualScriptJson.h"
#include "VisualScriptParameters.h"
#include "VisualScriptAuthoring.h"
#include <map>
#include <cmath>
#include <stdexcept>
#include <algorithm>

namespace PlayerControlsGraph {
VisualScriptGraph Build(PlayerControls::Kind kind, const CharacterMotorSettings& settings,
                        bool hasCamera, const EngineAPI::ScriptProperties& input,
                        bool stateMachine) {
    using N = VisualScriptNodeType;
    VisualScriptGraph graph;
    const auto add = [&](N type, float x, float y) { return graph.AddNode(type, x, y).id; };
    const auto action = [&](N type, const std::string& name, float x, float y) {
        const int id = add(type, x, y);
        graph.FindNode(id)->stringValue = name;
        return id;
    };
    const auto link = [&](int from, int out, int to, int in) {
        if (!graph.Connect(from, out, to, in))
            throw std::runtime_error("操作グラフの接続に失敗しました。");
    };
    const auto group = [&](const char* title, const char* description, std::vector<int> members) {
        auto& frame = graph.AddCommentFrame(0, 0);
        frame.title = title;
        frame.description = description;
        frame.moveMembers = true;
        frame.memberNodeIds = std::move(members);
        graph.FitCommentFrame(frame.id);
    };
    const int update = add(N::EventUpdate, 40, 100);
    if (!input.Get<bool>("自動入力", true)) {
        group("入力を無効にしたテンプレート",
              "毎フレームから必要な処理へ接続すると操作を有効にできます。", {update});
        if (stateMachine) {
            std::string error;
            if (!AddStateMachine(graph, settings, error))
                throw std::runtime_error(error);
        }
        return graph;
    }
    int source = update;
    if (hasCamera) {
        source = add(N::UpdatePlayerCamera, 400, 100);
        link(update, 0, source, 0);
        const int release = add(N::SetCharacterJumpHeld, 400, 520);
        graph.FindNode(release)->boolValue = false;
        link(source, 1, release, 0);
        const int mouse = add(N::MouseDelta, 40, 520), stick = add(N::GamepadRightStick, 40, 940);
        link(mouse, 0, source, 2);
        link(stick, 0, source, 3);
        group(
            "カメラと操作受付",
            "カメラ更新は物理移動後に反映。一人称はクリックで操作開始、Escで解放。操作待機ではジャンプ保持を解除します。",
            {update, source, release, mouse, stick});
    } else
        group("操作受付", "既存のゲームカメラを使用します。ここに独自の操作条件を追加できます。",
              {update});
    const int sequence = add(N::Sequence, 760, 100);
    link(source, 0, sequence, 0);
    if (input.Get<bool>("自動移動", true)) {
        const int move = add(N::SetCharacterMove, 1480, 100);
        const int vector = add(N::MakeVector3, 1120, 520);
        const int x =
            action(N::ActionValue, input.Get<std::string>("横移動アクション", "MoveX"), 760, 520);
        const int run =
            action(N::ActionPressed, input.Get<std::string>("走行アクション", "Sprint"), 1120, 940);
        std::vector<int> members{sequence, move, vector, x, run};
        link(sequence, 0, move, 0);
        link(x, 0, vector, 0);
        link(vector, 0, move, 2);
        link(run, 0, move, 3);
        if (!settings.horizontalOnly) {
            const int y = action(N::ActionValue,
                                 input.Get<std::string>("縦移動アクション", "MoveY"), 760, 940);
            link(y, 0, vector, settings.plane == 0 ? 1 : 2);
            members.push_back(y);
        }
        group(
            "移動・走行",
            "アクション名、方向ベクトル、走行条件を編集できます。速度や加減速は共通移動Inspector、または移動の設定変更ノードで調整します。",
            std::move(members));
    }
    const int actions = add(N::Sequence, 760, 1480);
    link(sequence, 1, actions, 0);
    if (input.Get<bool>("自動ジャンプ", true)) {
        const auto name = input.Get<std::string>("ジャンプアクション", "Jump");
        const int held = add(N::SetCharacterJumpHeld, 1120, 1480);
        const int pressed = action(N::ActionPressed, name, 760, 1900);
        const int branch = add(N::Branch, 1480, 1480);
        const int triggered = action(N::ActionTriggered, name, 1120, 1900);
        const int jump = add(N::RequestCharacterJump, 1840, 1480);
        link(actions, 0, held, 0);
        link(pressed, 0, held, 2);
        link(held, 0, branch, 0);
        link(triggered, 0, branch, 1);
        link(branch, 0, jump, 0);
        group(
            "ジャンプと高さ調整",
            "押した瞬間に要求し、押し続け状態で高さを調整。接地・先行入力・回数は共通移動が判定します。トップダウンではジャンプ有効設定は初期状態でオフです。",
            {actions, held, pressed, branch, triggered, jump});
    }
    if (input.Get<bool>("自動ダッシュ", true)) {
        const int branch = add(N::Branch, 1120, 2440);
        const int triggered = action(
            N::ActionTriggered, input.Get<std::string>("ダッシュアクション", "Dash"), 760, 2860);
        const int dash = add(N::RequestCharacterDash, 1480, 2440);
        link(actions, 1, branch, 0);
        link(triggered, 0, branch, 1);
        link(branch, 0, dash, 0);
        group(
            "ダッシュ",
            "条件を追加する場合は、このBranchと要求の間に接続します。要求の成功側でスタミナを減らすなどの処理を追加できます。",
            {branch, triggered, dash});
    }
    std::vector<int> events;
    int i = 0;
    for (auto type :
         {N::EventCharacterJumped, N::EventCharacterLanded, N::EventCharacterMoveStarted,
          N::EventCharacterMoveStopped, N::EventCharacterDashStarted, N::EventCharacterDashEnded}) {
        events.push_back(add(type, 40.f + 360.f * static_cast<float>(i % 3),
                             3440.f + 420.f * static_cast<float>(i / 3)));
        ++i;
    }
    group(
        "動作イベント・演出の接続先",
        "実際に発生したジャンプ・着地・移動・ダッシュにSEやアニメーションを接続できます。未接続のままでも構いません。",
        std::move(events));
    (void)kind;
    if (stateMachine) {
        std::string error;
        if (!AddStateMachine(graph, settings, error))
            throw std::runtime_error(error);
    }
    return graph;
}
bool AddStateMachine(VisualScriptGraph& graph, const CharacterMotorSettings& settings,
                     std::string& error) {
    using N = VisualScriptNodeType;
    using T = VisualScriptValueType;
    for (const auto& node : graph.GetNodes())
        if (node.type == N::EventState) {
            error = "状態管理は追加済みです。";
            return false;
        }
    auto result = graph;
    for (const auto* name : {"HP", "MaxHP"})
        if (const auto* v = result.FindVariable(name); v && v->type != T::Float) {
            error = std::string(name) + "はFloat変数にしてください。";
            return false;
        }
    const bool createHP = !result.FindVariable("HP");
    for (const auto* name : {"MaxHP", "HP"})
        if (!result.FindVariable(name)) {
            auto& v = result.AddVariable(T::Float);
            v.name = name;
            v.floatValue = 100;
            v.metadata.exposed = std::string(name) == "MaxHP";
            v.metadata.displayName = std::string(name) == "MaxHP" ? "最大HP" : "現在HP";
            v.metadata.category = "戦闘";
            v.metadata.hasRange = v.metadata.exposed;
            v.metadata.minimum = 1;
            v.metadata.maximum = 10000;
            v.metadata.description = "HPが0以下になると死亡状態へ遷移します。";
        }
    float top = 0;
    for (const auto& n : result.GetNodes())
        top = (std::max)(top, n.y + VisualScriptGraph::GetNodeHeight(n) + 600);
    top = std::ceil(top / 32) * 32;
    const auto add = [&](N type, float x, float y) { return result.AddNode(type, x, top + y).id; };
    const auto link = [&](int from, int pin, int to, int input) {
        if (!result.Connect(from, pin, to, input))
            throw std::runtime_error("状態プリセットの接続に失敗しました。");
    };
    const auto change = [&](const char* key, float x, float y, float priority) {
        int id = add(N::ChangeState, x, y);
        result.FindNode(id)->stringValue = key;
        result.FindNode(id)->floatValue = priority;
        return id;
    };
    const auto group = [&](const char* title, const char* text, const std::vector<int>& members) {
        auto& frame = result.AddCommentFrame();
        frame.title = title;
        frame.description = text;
        frame.memberNodeIds = members;
        frame.moveMembers = true;
        result.FitCommentFrame(frame.id);
    };
    const char* keys[] = {"Idle", "Move", "Airborne", "Dash", "Dead"};
    const char* labels[] = {"待機", "移動", "空中", "ダッシュ", "死亡"};
    std::vector<int> states;
    for (int i = 0; i < 5; ++i) {
        const int state = add(N::EventState, 32.f + static_cast<float>(i) * 384, 96);
        auto* n = result.FindNode(state);
        n->name = labels[i];
        n->stringValue = keys[i];
        n->key = i == 0 ? 1 : 0;
        n->boolValue = i != 4;
        states.push_back(state);
    }
    group(
        "状態の開始・更新・終了",
        "状態は同時に1つだけ実行します。開始／終了へアニメーションや音声を接続できます。死亡は移動操作を許可しません。",
        states);
    // One shared data query, with a separate execution path for each active state.
    const int motor = add(N::GetCharacterState, 32, 704), speed = add(N::GreaterFloat, 416, 704);
    result.FindNode(speed)->floatValueB = .05f;
    link(motor, 4, speed, 0);
    std::vector<int> transitions{motor, speed};
    for (int i = 0; i < 4; ++i) {
        const float y = 1312.f + static_cast<float>(i) * 1280;
        const int dash = add(N::Branch, 416, y), air = add(N::Branch, 800, y),
                  move = add(N::Branch, 1184, y);
        result.FindNode(air)->boolValue = false;
        link(states[i], 1, dash, 0);
        link(motor, 2, dash, 1);
        link(dash, 1, air, 0);
        if (settings.jumpEnabled || settings.horizontalOnly || settings.plane == 1)
            link(motor, 1, air, 1);
        link(air, 1, move, 0);
        link(speed, 0, move, 1);
        const int toDash = change("Dash", 800, y - 416, 20),
                  toAir = change("Airborne", 1184, y - 416, 10),
                  toMove = change("Move", 1568, y, 0), toIdle = change("Idle", 1568, y + 416, 0);
        link(dash, 0, toDash, 0);
        link(air, 0, toAir, 0);
        link(move, 0, toMove, 0);
        link(move, 1, toIdle, 0);
        for (int id : {dash, air, move, toDash, toAir, toMove, toIdle})
            transitions.push_back(id);
    }
    group(
        "移動状態の遷移条件",
        "ダッシュ中→ダッシュ、空中→空中、速度が0.05より大きい→移動、それ以外→待機。Branchや設定を編集して条件を組み替えられます。",
        transitions);
    const float y = 6656;
    const int update = add(N::EventUpdate, 32, y), hp = add(N::GetFloatVariable, 32, y + 416),
              greater = add(N::GreaterFloat, 416, y + 416), branch = add(N::Branch, 800, y),
              isDead = add(N::IsState, 416, y - 416), gate = add(N::Branch, 416, y),
              dead = change("Dead", 1184, y, 100);
    result.FindNode(hp)->stringValue = "HP";
    result.FindNode(greater)->floatValueB = 0;
    result.FindNode(isDead)->stringValue = "Dead";
    link(update, 0, gate, 0);
    link(isDead, 0, gate, 1);
    link(gate, 1, branch, 0);
    link(hp, 0, greater, 0);
    link(greater, 0, branch, 1);
    link(branch, 1, dead, 0);
    std::vector<int> health{update, hp, greater, branch, isDead, gate, dead};
    if (createHP) {
        const int start = add(N::EventStart, 1568, y),
                  max = add(N::GetFloatVariable, 1568, y + 416),
                  set = add(N::SetFloatVariable, 1952, y);
        result.FindNode(max)->stringValue = "MaxHP";
        result.FindNode(set)->stringValue = "HP";
        link(start, 0, set, 0);
        link(max, 0, set, 1);
        health.insert(health.end(), {start, max, set});
    }
    group(
        "HPと死亡",
        "最大HPはInspectorで個別設定できます。HPが0以下なら優先度100で死亡へ遷移します。復活はHPを回復して待機へ変更します。",
        health);
    const auto errors = VisualScriptAuthoring::Validate(result, false);
    if (!errors.empty()) {
        error = errors.front();
        return false;
    }
    graph = std::move(result);
    error.clear();
    return true;
}

namespace {
using namespace VisualScriptJson;
using J = JsonValue;
std::string Text(const J& object, const char* key, const std::string& fallback = {}) {
    const auto* p = object.Find(key);
    return p && p->type == J::Type::String ? p->string : fallback;
}
int Kind(const std::string& id) {
    for (int i = 0; i < 4; ++i)
        if (id == PlayerControls::ScriptId(static_cast<PlayerControls::Kind>(i)))
            return i;
    return -1;
}
J Component(const char* type, const std::string& identity) {
    auto c = Object();
    c.object = {{"type", String(type)},
                {"prefabComponentId", String(identity)},
                {"enabled", Boolean(true)}};
    return c;
}
} // namespace

bool IsController(const std::string& scriptType) {
    return Kind(scriptType) >= 0;
}
bool ConvertToEmbeddedGraph(GameObject& owner, EngineAPI::NativeScriptComponent& native,
                            std::string& error) {
    if (native.GetOwner() != &owner || !IsController(native.GetScriptType())) {
        error = "標準操作テンプレートを選択してください。";
        return false;
    }
    if (owner.GetScene()->IsRuntimeUpdateEnabled() || owner.GetScene()->HasPendingDebugFrame()) {
        error = "実行中は変換できません。";
        return false;
    }
    auto* script = owner.GetComponent<VisualScriptComponent>();
    if (script && script->IsEnabled() != native.IsEnabled()) {
        error = "統合する2つのスクリプトの有効状態を揃えてから変換してください。";
        return false;
    }
    // Validate the old graph before any structural mutation.
    if (script) {
        const auto issues = VisualScriptAuthoring::Validate(script->GetGraph(), false);
        if (!issues.empty()) {
            error = issues.front();
            return false;
        }
    }
    if (!PlayerControls::Upgrade(owner, native)) {
        error = "操作テンプレートを変換できません。";
        return false;
    }
    auto* motor = owner.GetComponent<CharacterMotorComponent>();
    const auto* rig = owner.GetComponent<PlayerCameraRig>();
    const auto added = Build(static_cast<PlayerControls::Kind>(Kind(native.GetScriptType())),
                             motor->settings, rig != nullptr, native.GetProperties(), false);
    auto graph = script ? script->GetGraph() : VisualScriptGraph{};
    float offset = 0;
    for (const auto& node : graph.GetNodes())
        offset = (std::max)(offset, node.y + VisualScriptGraph::GetNodeHeight(node) + 440);
    std::map<int, int> ids;
    for (const auto& node : added.GetNodes()) {
        const int id = graph.AddNode(node.type, node.x, node.y + offset).id;
        ids[node.id] = id;
        auto copy = node;
        copy.id = id;
        copy.y += offset;
        *graph.FindNode(id) = std::move(copy);
    }
    for (const auto& link : added.GetLinks())
        if (!graph.Connect(ids.at(link.sourceNodeId), link.sourcePinIndex,
                           ids.at(link.targetNodeId), link.targetPinIndex)) {
            error = "統合グラフを接続できません。";
            return false;
        }
    for (const auto& frame : added.GetCommentFrames()) {
        auto& copy = graph.AddCommentFrame();
        const int id = copy.id;
        copy = frame;
        copy.id = id;
        copy.y += offset;
        for (auto& member : copy.memberNodeIds)
            member = ids.at(member);
    }
    const auto issues = VisualScriptAuthoring::Validate(graph, false);
    if (!issues.empty()) {
        error = issues.front();
        return false;
    }
    if (!script)
        script = owner.AddComponent<VisualScriptComponent>(native.GetInputManager());
    auto state = script->CaptureAuthoringState();
    state.graph = std::move(graph);
    state.path.clear();
    state.guid.clear();
    state.baselineFileText.clear();
    state.baselineKnown = state.baselineExists = false;
    if (!script->RestoreAuthoringState(state)) {
        error = script->GetLastError();
        return false;
    }
    if (auto* camera = owner.GetComponent<PlayerCameraRig>())
        camera->settings.automaticUpdate = false;
    script->SetEnabled(native.IsEnabled());
    owner.RemoveComponent(&native);
    error.clear();
    return true;
}
bool MigrateSceneJson(std::string& sceneJson, std::string& error) {
    if (sceneJson.find("Builtin.Controls.") == std::string::npos)
        return true;
    try {
        J root;
        if (!JsonParser(sceneJson).Parse(root, error))
            return false;
        auto found = root.object.find("gameObjects");
        if (found == root.object.end() || found->second.type != J::Type::Array)
            return true;
        auto* objects = &found->second;
        bool changed = false;
        for (auto& object : objects->array) {
            auto it = object.object.find("components");
            if (it == object.object.end() || it->second.type != J::Type::Array)
                continue;
            auto& components = it->second.array;
            int native = -1, motor = -1, rig = -1;
            bool visual = false;
            for (size_t n = 0; n < components.size(); ++n) {
                const auto type = Text(components[n], "type");
                if (type == "VisualScript")
                    visual = true;
                if (type == "CharacterMotor")
                    motor = static_cast<int>(n);
                if (type == "PlayerCameraRig")
                    rig = static_cast<int>(n);
                if (type == "NativeScript" && Kind(Text(components[n], "scriptType")) >= 0)
                    native = static_cast<int>(n);
            }
            // User graphs must not be replaced or detached from a shared .vscript without an
            // explicit edit.
            if (native < 0 || visual)
                continue;
            const auto original = components[native];
            const int kind = Kind(Text(original, "scriptType"));
            EngineAPI::ScriptProperties p;
            if (!p.LoadJson(Text(original, "propertiesJson"), error))
                return false;
            const auto identity =
                Text(original, "prefabComponentId",
                     VisualScriptParameters::LegacyId("prefab-component-v1", "NativeScript#0"));
            CharacterMotorSettings settings;
            if (motor >= 0) {
                if (!CharacterMotorSettings::FromJson(Text(components[motor], "settingsJson"),
                                                      settings, error))
                    return false;
            } else {
                settings.speed = p.Get<float>("移動速度", 5);
                settings.jumpSpeed = p.Get<float>("ジャンプ速度", 6);
                settings.plane = kind < 2 ? 0 : 1;
                settings.horizontalOnly = kind == 1;
                settings.jumpEnabled = kind != 0;
                settings.acceleration = settings.deceleration = 0;
                settings.airControl = 1;
                settings.runMultiplier = 1;
                settings.variableJump = false;
                settings.coyoteTime = settings.jumpBuffer = 0;
                settings.fallGravity = 1;
                settings.dashEnabled = false;
                settings.reference = kind == 3 ? 1 : 0;
                if (!settings.Validate(error))
                    return false;
                auto c = Component("CharacterMotor",
                                   VisualScriptParameters::LegacyId("controls-motor-v1", identity));
                c.object["settingsJson"] = String(settings.ToJson());
                c.object["referenceId"] = Number(0);
                components.push_back(std::move(c));
            }
            const auto cameraId = p.Get<EngineAPI::ObjectReference>("カメラ").id;
            if (rig < 0 && cameraId && p.Get<bool>("カメラを使用", true)) {
                PlayerCameraSettings camera;
                camera.mode = kind;
                camera.automaticUpdate = false;
                camera.sharpness = camera.lookAhead = 0;
                camera.distance = kind < 2 ? 18.f : 7.28f;
                camera.avoidObstacles = false;
                camera.minPitch = -1.48f;
                camera.maxPitch = 1.48f;
                camera.lockPointer = kind == 3;
                camera.sensitivity = p.Get<float>("マウス感度", .0025f);
                camera.stickSpeed = p.Get<float>("スティック視点速度", 2.2f);
                camera.invertY = p.Get<bool>("上下反転", false);
                for (const auto& cameraObject : objects->array) {
                    const auto* id = cameraObject.Find("id");
                    if (id && id->type == J::Type::Number &&
                        id->number == static_cast<double>(cameraId))
                        if (const auto* list = cameraObject.Find("components");
                            list && list->type == J::Type::Array)
                            for (const auto& c : list->array)
                                if (Text(c, "type") == "Camera")
                                    if (const auto* fov = c.Find("fovY");
                                        fov && fov->type == J::Type::Number)
                                        camera.fov = static_cast<float>(fov->number);
                }
                if (!camera.Validate(error))
                    return false;
                auto c =
                    Component("PlayerCameraRig",
                              VisualScriptParameters::LegacyId("controls-camera-v1", identity));
                c.object["settingsJson"] = String(camera.ToJson());
                c.object["targetId"] = object.object.at("id");
                c.object["cameraId"] = Number(static_cast<double>(cameraId));
                c.object["visualId"] =
                    Number(static_cast<double>(p.Get<EngineAPI::ObjectReference>("外見").id));
                rig = static_cast<int>(components.size());
                components.push_back(std::move(c));
            } else if (rig >= 0) {
                PlayerCameraSettings camera;
                if (!PlayerCameraSettings::FromJson(Text(components[rig], "settingsJson"), camera,
                                                    error))
                    return false;
                camera.automaticUpdate = false;
                components[rig].object["settingsJson"] = String(camera.ToJson());
            }
            auto graph =
                Build(static_cast<PlayerControls::Kind>(kind), settings, rig >= 0, p, false);
            // Loading the same legacy controller must produce the same graph.
            // New user-created graphs still receive fresh IDs in Build().
            for (auto& node : graph.GetNodes())
                node.authoringId = VisualScriptParameters::LegacyId(
                    "controls-node-v1", identity + ":" + std::to_string(node.id));
            const auto issues = VisualScriptAuthoring::Validate(graph, false);
            if (!issues.empty()) {
                error = issues.front();
                return false;
            }
            auto script = Component("VisualScript", identity);
            script.object["enabled"] = original.object.at("enabled");
            script.object["scriptPath"] = String("");
            script.object["scriptGuid"] = String("");
            script.object["graphJson"] = String(graph.ToJson());
            script.object["parametersJson"] =
                String(VisualScriptParameters::Serialize(VisualScriptParameterState{}));
            script.object["objectReferences"] = Array();
            script.object["breakpoints"] = Array();
            script.object["functionBreakpoints"] = Object();
            components[native] = std::move(script);
            changed = true;
        }
        if (changed)
            sceneJson = Dump(root);
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}
} // namespace PlayerControlsGraph
