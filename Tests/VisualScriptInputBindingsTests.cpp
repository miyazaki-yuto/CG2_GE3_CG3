#include "ControllerSettings.h"
#include "GameObject.h"
#include "InputManager.h"
#include "PlayerControlsGraph.h"
#include "Scene.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptEditor.h"
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#include <cmath>
#include <iostream>
#include <stdexcept>
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
using S = InputActionSource;
void Check(bool ok, const std::string& error) {
    if (!ok)
        throw std::runtime_error(error);
}
float Evaluate(InputManager& input, N type, const InputBindingOverride& bindings,
               bool inherited = false) {
    VisualScriptGraph graph;
    graph.Clear();
    graph.AddVariable(type == N::ActionValue ? T::Float : T::Boolean).name = "Result";
    const int event = graph.AddNode(N::EventUpdate).id;
    const int node = graph.AddNode(type).id;
    const int set =
        graph.AddNode(type == N::ActionValue ? N::SetFloatVariable : N::SetBooleanVariable).id;
    graph.FindNode(node)->stringValue = "Jump";
    graph.FindNode(node)->actionBindings = bindings;
    if (inherited)
        graph.FindNode(node)->actionBindings.reset();
    graph.FindNode(set)->stringValue = "Result";
    Check(graph.Connect(event, 0, set, 0) && graph.Connect(node, 0, set, 1),
          "Runtime fixture connection");
    Scene scene;
    auto& owner = scene.CreateGameObject("Player");
    VisualScriptRuntime runtime;
    runtime.ResetVariables(graph);
    std::string error;
    Check(runtime.ExecuteEvent(graph, N::EventUpdate, owner, &input, .016f, error), error);
    const auto result = runtime.GetRuntimeVariables(&owner).at("Result");
    return type == N::ActionValue ? result.number : result.boolean ? 1.f : 0.f;
}
void CPU() {
    InputManager input;
    std::string error;
    const auto original = input.GetActionBindings();
    const std::vector<InputActionBinding> custom{{S::Key, 'F', 1},
                                                 {S::GamepadButton, XINPUT_GAMEPAD_B, 1}};
    InputManager::FrameState frame;
    frame.keyboard[DIK_F] = 0x80;
    input.RestoreFrameState(frame);
    Check(Evaluate(input, N::ActionPressed, custom) == 1 &&
              Evaluate(input, N::ActionTriggered, custom) == 1 &&
              Evaluate(input, N::ActionReleased, custom) == 0,
          "First press not detected");
    frame.previousKeyboard = frame.keyboard;
    input.RestoreFrameState(frame);
    Check(Evaluate(input, N::ActionPressed, custom) == 1 &&
              Evaluate(input, N::ActionTriggered, custom) == 0,
          "Repeated held input triggered");
    frame.keyboard = {};
    input.RestoreFrameState(frame);
    Check(Evaluate(input, N::ActionReleased, custom) == 1 &&
              Evaluate(input, N::ActionPressed, custom) == 0,
          "Release lost");
    frame = {};
    frame.connected = true;
    frame.previousGamepad.Gamepad.wButtons = XINPUT_GAMEPAD_B;
    frame.gamepad = frame.previousGamepad;
    frame.keyboard[DIK_F] = 0x80;
    input.RestoreFrameState(frame);
    Check(Evaluate(input, N::ActionTriggered, custom) == 0,
          "Second device retriggered held action");
    frame = {};
    frame.mouse.rgbButtons[1] = 0x80;
    input.RestoreFrameState(frame);
    Check(Evaluate(input, N::ActionTriggered,
                   std::vector<InputActionBinding>{{S::MouseButton, 1, 1}}) == 1,
          "Mouse binding failed");
    frame = {};
    frame.keyboard[DIK_A] = 0x80;
    input.RestoreFrameState(frame);
    const std::vector<InputActionBinding> axis{
        {S::Key, 'A', -1}, {S::Key, 'D', 1}, {S::LeftStickX, 0, 1}};
    Check(Evaluate(input, N::ActionValue, axis) == -1, "Negative movement lost");
    frame.keyboard[DIK_D] = 0x80;
    input.RestoreFrameState(frame);
    Check(Evaluate(input, N::ActionValue, axis) == 0, "Opposed movement failed");
    frame = {};
    frame.connected = true;
    frame.gamepad.Gamepad.sThumbLX = 32767;
    input.RestoreFrameState(frame);
    Check(Evaluate(input, N::ActionValue, axis) == 1, "Analog movement failed");
    Check(Evaluate(input, N::ActionPressed, std::vector<InputActionBinding>{}) == 0,
          "Empty override inherited instead of disabling");
    frame = {};
    frame.actions["Jump"] = {1.f, 0.f};
    input.RestoreFrameState(frame);
    Check(Evaluate(input, N::ActionTriggered, {}, true) == 1,
          "Legacy project action stopped working");
    Check(input.GetActionBindings().at("Jump")[0].code == original.at("Jump")[0].code,
          "Local binding mutated project actions");

    VisualScriptGraph graph;
    graph.Clear();
    const int held = graph.AddNode(N::ActionPressed).id,
              triggered = graph.AddNode(N::ActionTriggered).id;
    const int other = graph.AddNode(N::ActionTriggered).id;
    graph.FindNode(other)->stringValue = "Dash";
    const auto before = graph.ToJson();
    Check(graph.SetActionBindings(held, custom, error), error);
    Check(graph.FindNode(triggered)->actionBindings && !graph.FindNode(other)->actionBindings,
          "Related input readers not synchronized or unrelated input changed");
    VisualScriptGraph loaded;
    Check(loaded.LoadFromJson(graph.ToJson(), error) && loaded.ToJson() == graph.ToJson(), error);
    Check(VisualScriptAuthoring::Validate(graph).empty(), "New bindings failed validation");
    auto bad = custom;
    bad[0].code = 999;
    const auto snapshot = graph.ToJson();
    Check(!graph.SetActionBindings(held, bad, error) && graph.ToJson() == snapshot,
          "Invalid input partially applied");
    Check(graph.SetActionBindings(held, {}, error) && graph.ToJson() == before,
          "Reset did not restore inheritance");
    auto old = VisualScriptJson::JsonValue{};
    Check(VisualScriptJson::JsonParser(before).Parse(old, error), error);
    old.object["formatVersion"] = VisualScriptJson::Number(10);
    Check(loaded.LoadFromJson(VisualScriptJson::Dump(old), error) &&
              !loaded.FindNode(held)->actionBindings,
          error);
    // All template kinds use editable action readers, with no native input script required.
    for (int kind = 0; kind < 4; ++kind) {
        CharacterMotorSettings settings;
        auto built = PlayerControlsGraph::Build(static_cast<PlayerControls::Kind>(kind), settings,
                                                true, {}, false);
        bool found = false;
        for (const auto& n : built.GetNodes())
            if (VisualScriptGraph::IsActionInput(n.type)) {
                found = true;
                Check(built.SetActionBindings(n.id, custom, error), error);
                break;
            }
        Check(found && VisualScriptAuthoring::Validate(built).empty(),
              "Template inputs not editable");
    }
    std::cout << "PASS: keyboard/mouse/gamepad/axis, press/hold/release, inherited/disabled "
                 "inputs, synchronized edits, reset, invalid-edit atomicity, save/load, format10 "
                 "and four templates\n";
}
void UI() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1500, 1500};
    io.DeltaTime = 1.f / 60;
    unsigned char* pixels = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    Scene scene;
    scene.SetRuntimeUpdateEnabled(false);
    auto& owner = scene.CreateGameObject("Input test");
    auto* component = owner.AddComponent<VisualScriptComponent>();
    auto& graph = component->GetGraph();
    graph.Clear();
    const int node = graph.AddNode(N::ActionTriggered, 20, 20).id;
    const int held = graph.AddNode(N::ActionPressed, 400, 20).id;
    VisualScriptEditor editor;
    const auto draw = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({1450, 1400});
        editor.Draw(&owner);
        ImGui::Render();
    };
    draw();
    draw();
    ImGuiWindow* canvas = nullptr;
    for (auto* window : ImGui::GetCurrentContext()->Windows)
        if (std::string(window->Name).find("VisualScriptCanvas") != std::string::npos)
            canvas = window;
    Check(canvas != nullptr, "Input canvas missing");
    ImGui::FocusWindow(canvas);
    const auto nodeSeed = ImHashData(&node, sizeof(node), canvas->ID);
    int index = 0;
    const auto rowSeed = ImHashData(&index, sizeof(index), nodeSeed);
    ImGui::ActivateItemByID(ImHashStr("###BindingChoice", 0, rowSeed));
    draw();
    auto* popup = ImGui::FindWindowByName("##Combo_00");
    Check(popup && popup->Active, "Binding choice popup missing");
    draw();
    draw();
    const auto tabs = popup->GetID("InputDevices");
    const auto keyTab = ImHashStr("キー", 0, tabs);
    const auto target = ImHashStr("キー: F", 0, keyTab);
    ImGui::GetCurrentContext()->NavId = target;
    ImGui::GetCurrentContext()->NavWindow = popup;
    ImGui::ActivateItemByID(target);
    draw();
    draw();
    Check(graph.FindNode(node)->actionBindings &&
              graph.FindNode(node)->actionBindings->at(0).code == 'F',
          "Real key menu did not change F");
    Check(graph.FindNode(held)->actionBindings &&
              graph.FindNode(held)->actionBindings->at(0).code == 'F',
          "Real key menu did not synchronize held reader");
    // Undo is the same keyboard operation used by the canvas.
    ImGui::FocusWindow(canvas);
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_Z, true);
    draw();
    io.AddKeyEvent(ImGuiKey_Z, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    draw();
    Check(!graph.FindNode(node)->actionBindings && !graph.FindNode(held)->actionBindings,
          "One Undo did not restore both readers");
    const auto original = graph.ToJson();
    for (auto mode : {VisualScriptEditor::EditMode::Simple, VisualScriptEditor::EditMode::Standard,
                      VisualScriptEditor::EditMode::Detailed}) {
        editor.SetEditMode(mode);
        draw();
        draw();
    }
    Check(graph.ToJson() == original, "View mode changed bindings");
    ImGui::DestroyContext();
    std::cout << "PASS: actual ImGui key selection, synchronized readers, one Undo and view-only "
                 "three modes\n";
}
int main() {
    try {
        CPU();
        UI();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
