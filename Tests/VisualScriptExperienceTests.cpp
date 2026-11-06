#include "VisualScriptEditor.h"
#include "VisualScriptMaterialNodes.h"
#include "VisualScriptMaterialUI.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptRuntime.h"
#include "VisualScriptComponent.h"
#include "Scene.h"
#include "GameObject.h"
#include "Engine.h"
#include "Graphics.h"
#include "ShaderGraphEditor.h"
#include "Material.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "MaterialAPI.h"
#include "AssetManager.h"
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#include <crtdbg.h>
#include <iostream>
#include <cmath>
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
void Check(bool ok, const std::string& error) {
    if (!ok)
        throw std::runtime_error(error);
}
void Wire(VisualScriptGraph& g, int a, int ap, int b, int bp) {
    std::string e;
    Check(g.Connect(a, ap, b, bp, &e), e);
}
void CPU() {
    std::string error;
    VisualScriptGraph graph;
    graph.Clear();
    const int node = graph.AddNode(N::SetMaterialFloat).id;
    ShaderParameterDefinition p;
    p.id = "stable-color";
    p.name = "Tint";
    p.type = ShaderParameterType::Float4;
    p.color = true;
    p.defaultValue.type = p.type;
    p.defaultValue.floats = {.2f, .5f, .8f, .7f};
    const int scalar = graph.AddNode(N::FloatValue).id;
    Wire(graph, scalar, 0, node, 2);
    const auto connected = graph.ToJson();
    Check(!MaterialNodes::SelectParameter(graph, node, p, error) && graph.ToJson() == connected &&
              !error.empty(),
          "Field selection discarded a connected value");
    graph.DisconnectInput(node, 2);
    Check(MaterialNodes::SelectParameter(graph, node, p, error), error);
    Check(graph.FindNode(node)->type == N::SetMaterialColor &&
              graph.FindNode(node)->stringValue == p.id &&
              graph.FindNode(node)->vectorValue.y == .5f && graph.FindNode(node)->floatValue == .7f,
          "Field selection did not select typed color/defaults");
    const auto identity = graph.FindNode(node)->authoringId;
    p.type = ShaderParameterType::Bool;
    p.id = "enabled";
    Check(MaterialNodes::SelectParameter(graph, node, p, error) &&
              graph.FindNode(node)->type == N::SetMaterialBoolean &&
              graph.FindNode(node)->authoringId == identity,
          "Selection changed stable node identity");
    VisualScriptGraph repair;
    repair.Clear();
    const int rgb = repair.AddNode(N::GetMaterialColor).id, target = repair.AddNode(N::AddFloat).id;
    Check(MaterialNodes::ConnectBrightness(repair, rgb, 0, target, 0, error), error);
    Check(repair.GetNodes().size() == 3 && repair.GetLinks().size() == 2,
          "Brightness repair did not add and connect once");
    VisualScriptGraph loaded;
    Check(loaded.LoadFromJson(repair.ToJson(), error), error);
    const auto catalog = VisualScriptAuthoring::ExportCatalog();
    Check(catalog.find("ColorBrightness.RGB") != std::string::npos, "Brightness named API missing");
    int call = 0;
    VisualScriptGraph recipe;
    recipe.Clear();
    Check(recipe.AddProcessSet(0, "color-id", "ガラスの色", 0, "main", call, error), error);
    Check(recipe.GetFunctions().size() == 1 && recipe.FindNode(call)->type == N::CallFunction &&
              VisualScriptAuthoring::Validate(recipe, false).empty(),
          "Editable process set invalid");
    Check(loaded.LoadFromJson(recipe.ToJson(), error) && loaded.ToJson() == recipe.ToJson(), error);
    Check(recipe.AddProcessSet(2, "", "", 0, "main", call, error), error);
    Check(VisualScriptAuthoring::Validate(recipe, false).empty(), "Brightness process set invalid");
    std::cout
        << "PASS: automatic typed field selection, atomic connected-value rejection, stable IDs, brightness repair/API and editable recipe serialization\n";
    // Two concurrent calls into the same waiting subgraph keep independent locals/results.
    VisualScriptGraph g;
    g.Clear();
    g.AddVariable(T::Float).name = "A";
    g.AddVariable(T::Float).name = "B";
    auto& f = g.AddFunction("Wait", false, true);
    const auto fn = f.id;
    VisualScriptFunctionPort argument;
    argument.id = "value";
    argument.name = "値";
    argument.type = T::Float;
    f.inputs = {argument};
    f.outputs = {argument};
    f.outputs[0].id = "result";
    f.graph.AddVariable(T::Float).name = "saved";
    const int save = f.graph.AddNode(N::SetFloatVariable).id, wait = f.graph.AddNode(N::Delay).id,
              get = f.graph.AddNode(N::GetFloatVariable).id;
    f.graph.FindNode(save)->stringValue = f.graph.FindNode(get)->stringValue = "saved";
    f.graph.FindNode(wait)->floatValue = .1f;
    g.RefreshFunctionSignatures();
    f.graph.DisconnectInput(2, 0);
    Wire(f.graph, 1, 0, save, 0);
    Wire(f.graph, 1, 1, save, 1);
    Wire(f.graph, save, 0, wait, 0);
    Wire(f.graph, wait, 0, 2, 0);
    Wire(f.graph, get, 0, 2, 1);
    const int start = g.AddNode(N::EventStart).id, seq = g.AddNode(N::Sequence).id;
    const int a = g.AddFunctionCall(*g.FindFunction(fn)).id,
              b = g.AddFunctionCall(*g.FindFunction(fn)).id;
    const int va = g.AddNode(N::FloatValue).id, vb = g.AddNode(N::FloatValue).id,
              sa = g.AddNode(N::SetFloatVariable).id, sb = g.AddNode(N::SetFloatVariable).id;
    g.FindNode(va)->floatValue = 10;
    g.FindNode(vb)->floatValue = 20;
    g.FindNode(sa)->stringValue = "A";
    g.FindNode(sb)->stringValue = "B";
    Wire(g, start, 0, seq, 0);
    Wire(g, seq, 0, a, 0);
    Wire(g, seq, 1, b, 0);
    Wire(g, va, 0, a, 1);
    Wire(g, vb, 0, b, 1);
    Wire(g, a, 0, sa, 0);
    Wire(g, b, 0, sb, 0);
    Wire(g, a, 1, sa, 1);
    Wire(g, b, 1, sb, 1);
    Check(VisualScriptAuthoring::Validate(g).empty(), "Waiting function validation");
    Scene scene;
    auto& owner = scene.CreateGameObject("Test");
    VisualScriptRuntime runtime;
    runtime.SetTraceEnabled(true);
    runtime.ResetVariables(g);
    Check(runtime.ExecuteEvent(g, N::EventStart, owner, nullptr, 0, error), error);
    Check(runtime.GetRuntimeVariables(&owner).at("A").number == 0 &&
              runtime.GetRuntimeVariables(&owner).at("B").number == 0,
          "Continuation ran before wait");
    Check(runtime.Tick(g, owner, nullptr, .05f, error), error);
    Check(runtime.GetRuntimeVariables(&owner).at("A").number == 0, "Wait resumed too early");
    Check(runtime.Tick(g, owner, nullptr, .06f, error), error);
    Check(runtime.GetRuntimeVariables(&owner).at("A").number == 10 &&
              runtime.GetRuntimeVariables(&owner).at("B").number == 20,
          "Waiting calls mixed locals/results or lost caller continuation");

    auto defaults = g;
    defaults.DisconnectInput(a, 1);
    defaults.DisconnectInput(b, 1);
    defaults.FindNode(a)->functionDefaultsOverridden =
        defaults.FindNode(b)->functionDefaultsOverridden = true;
    defaults.FindNode(a)->functionInputs[0].floatValue = 111;
    defaults.FindNode(b)->functionInputs[0].floatValue = 222;
    defaults.FindFunction(fn)->inputs[0].name = "名前を変更";
    defaults.RefreshFunctionSignatures();
    Check(defaults.FindNode(a)->functionInputs[0].floatValue == 111,
          "Signature refresh lost explicit call defaults");
    Check(loaded.LoadFromJson(defaults.ToJson(), error) && loaded.ToJson() == defaults.ToJson(),
          error);
    runtime.ResetVariables(defaults);
    Check(runtime.ExecuteEvent(defaults, N::EventStart, owner, nullptr, 0, error) &&
              runtime.Tick(defaults, owner, nullptr, .2f, error),
          error);
    Check(runtime.GetRuntimeVariables(&owner).at("A").number == 111 &&
              runtime.GetRuntimeVariables(&owner).at("B").number == 222,
          "Per-call input defaults were ignored");
    auto nested = g;
    auto& wrapper = nested.AddFunction("Outer", false, true);
    const auto outer = wrapper.id;
    wrapper.inputs = nested.FindFunction(fn)->inputs;
    wrapper.outputs = nested.FindFunction(fn)->outputs;
    const int child = wrapper.graph.AddFunctionCall(*nested.FindFunction(fn)).id;
    const int secondWait = wrapper.graph.AddNode(N::Delay).id;
    wrapper.graph.FindNode(secondWait)->floatValue = .1f;
    nested.RefreshFunctionSignatures();
    wrapper.graph.DisconnectInput(2, 0);
    Wire(wrapper.graph, 1, 0, child, 0);
    Wire(wrapper.graph, 1, 1, child, 1);
    Wire(wrapper.graph, child, 0, secondWait, 0);
    Wire(wrapper.graph, secondWait, 0, 2, 0);
    Wire(wrapper.graph, child, 1, 2, 1);
    nested.FindNode(a)->functionId = nested.FindNode(b)->functionId = outer;
    nested.RefreshFunctionSignatures();
    Check(VisualScriptAuthoring::Validate(nested).empty(), "Nested waiting subgraphs invalid");
    runtime.ResetVariables(nested);
    Check(runtime.ExecuteEvent(nested, N::EventStart, owner, nullptr, 0, error), error);
    Check(runtime.Tick(nested, owner, nullptr, .12f, error) &&
              runtime.GetRuntimeVariables(&owner).at("A").number == 0,
          "Nested wait skipped second delay");
    Check(runtime.Tick(nested, owner, nullptr, .12f, error), error);
    Check(runtime.GetRuntimeVariables(&owner).at("A").number == 10 &&
              runtime.GetRuntimeVariables(&owner).at("B").number == 20,
          "Nested wait lost caller frames/results");

    runtime.ResetVariables(g);
    Check(runtime.ExecuteEvent(g, N::EventStart, owner, nullptr, 0, error), error);
    g.FindNode(va)->floatValue = 11;
    Check(!runtime.Tick(g, owner, nullptr, .2f, error) && error.find("編集") != std::string::npos,
          "Edited waiting document was resumed");
    runtime.ResetVariables(g);
    Check(runtime.ExecuteEvent(g, N::EventStart, owner, nullptr, 0, error), error);
    runtime.CancelTimers();
    Check(runtime.Tick(g, owner, nullptr, 1, error) &&
              runtime.GetRuntimeVariables(&owner).at("A").number == 0,
          "Cancelled process set resumed");
    auto invalid = g;
    invalid.FindFunction(fn)->subgraph = false;
    Check(!VisualScriptAuthoring::Validate(invalid).empty(),
          "Plain synchronous function accepted Delay");
    invalid = g;
    invalid.FindFunction(fn)->graph.AddNode(N::Sequence);
    Check(!VisualScriptAuthoring::Validate(invalid).empty(), "Waiting Sequence accepted");
    std::cout
        << "PASS: independent concurrent waiting subgraphs, local values and caller returns, cancellation, edited-document rejection and synchronous-function restrictions\n";
    // The mode is view-only. A real editor frame in every mode must leave the graph intact.
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1600, 1500};
    io.DeltaTime = 1.f / 60;
    unsigned char* pixels = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    auto* component = owner.AddComponent<VisualScriptComponent>();
    component->GetGraph() = recipe;
    VisualScriptEditor editor;
    const auto original = component->GetGraph().ToJson();
    for (auto mode : {VisualScriptEditor::EditMode::Simple, VisualScriptEditor::EditMode::Standard,
                      VisualScriptEditor::EditMode::Detailed}) {
        editor.SetEditMode(mode);
        for (int frame = 0; frame < 2; ++frame) {
            ImGui::NewFrame();
            ImGui::SetNextWindowSize({1450, 1400});
            editor.Draw(&owner);
            ImGui::Render();
        }
        Check(component->GetGraph().ToJson() == original, "Mode switch edited graph data");
    }
    const auto view = editor.GetWorkspaceView();
    VisualScriptEditor restored;
    restored.SetWorkspaceView(view);
    Check(restored.GetEditMode() == VisualScriptEditor::EditMode::Detailed,
          "Personal mode state lost");
    ImGui::DestroyContext();
    std::cout << "PASS: real ImGui three-mode editor and view-only mode persistence\n";
}
void GPU() {
    Engine engine;
    engine.Initialize(GetModuleHandle(nullptr), SW_HIDE);
    auto* graphics = engine.GetGraphics();
    std::string error;
    ShaderGraphEditor shader;
    shader.Initialize(graphics);
    shader.CreatePreset(ShaderGraphEditor::Preset::Basic);
    shader.SetGraphName("ExperienceMaterial");
    Check(shader.SaveGraph("Resources/ExperienceMaterial.shadergraph.json") &&
              shader.SaveAndCompile(),
          shader.Status());
    const auto color = shader.FindNode(2)->propertyId;
    Check(
        VisualScriptAuthoring::WriteText(
            "Resources/Cube.obj",
            "v -0.5 -0.5 -0.5\nv 0.5 -0.5 -0.5\nv 0.5 0.5 -0.5\nv -0.5 0.5 -0.5\nv -0.5 -0.5 0.5\nv 0.5 -0.5 0.5\nv 0.5 0.5 0.5\nv -0.5 0.5 0.5\nf 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\nf 1 2 6\nf 1 6 5\nf 4 8 7\nf 4 7 3\nf 1 5 8\nf 1 8 4\nf 2 3 7\nf 2 7 6\n",
            error),
        error);
    graphics->BeginDraw();
    auto model = std::shared_ptr<Model>(graphics->CreateModel("Resources/Cube.obj"));
    Check(model != nullptr, "Recipe model");
    Scene scene;
    scene.SetAssetManager(engine.GetAssetManager());
    auto& owner = scene.CreateGameObject("Enemy");
    auto* renderer = owner.AddComponent<ModelRendererComponent>(
        model, graphics->LoadTexture("Resources/white.png"));
    renderer->SetShaderMaterial(0, graphics->CreateMaterial("ExperienceMaterial"));
    ShaderParameterValue original;
    original.type = ShaderParameterType::Float4;
    original.floats = {.2f, .6f, .8f, .75f};
    Check(EngineAPI::Materials::Set(owner, 0, color, original, error), error);
    VisualScriptGraph graph;
    graph.Clear();
    int call = 0;
    Check(graph.AddProcessSet(0, color, "色", 0, "main", call, error), error);
    const int start = graph.AddNode(N::EventStart).id;
    Wire(graph, start, 0, call, 0);
    VisualScriptRuntime runtime;
    runtime.ResetVariables(graph);
    Check(runtime.ExecuteEvent(graph, N::EventStart, owner, nullptr, 0, error), error);
    ShaderParameterValue value;
    Check(EngineAPI::Materials::Get(owner, 0, color, value, error), error);
    Check(value.floats[0] == 1 && value.floats[1] == 0,
          "Red pulse did not change individual material");
    Check(runtime.Tick(graph, owner, nullptr, .05f, error), error);
    Check(runtime.Tick(graph, owner, nullptr, .1f, error), error);
    Check(EngineAPI::Materials::Get(owner, 0, color, value, error) &&
              value.floats == original.floats,
          "Pulse restored defaults instead of captured RGBA");

    // Exercise the actual field menu: selection switches Float to Color in one edit.
    VisualScriptGraph uiGraph;
    uiGraph.Clear();
    const int editNode = uiGraph.AddNode(N::SetMaterialFloat).id;
    std::vector<VisualScriptGraph> edits;
    const auto drawControls = [&](int mode) {
        graphics->EndDraw();
        graphics->BeginDraw();
        ImGui::GetIO().DisplaySize = {1600, 1700};
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({900, 1400});
        ImGui::Begin("MaterialNodeExperience");
        const auto at = ImGui::GetCursorScreenPos();
        const auto before = uiGraph;
        if (DrawMaterialNode(
                *uiGraph.FindNode(editNode), engine.GetAssetManager(), renderer, 420,
                [&](float y) { ImGui::SetCursorScreenPos({at.x, at.y + y}); }, &uiGraph, mode,
                &error))
            edits.push_back(before);
        ImGui::End();
    };
    drawControls(0);
    drawControls(0);
    auto* window = ImGui::FindWindowByName("MaterialNodeExperience");
    Check(window != nullptr, "Material node panel");
    ImGui::FocusWindow(window);
    ImGui::ActivateItemByID(window->GetID("###MaterialParameter"));
    drawControls(0);
    auto* popup = ImGui::FindWindowByName("##Combo_00");
    Check(popup != nullptr, "Material field menu did not open");
    const auto selected = ImHashStr("色", 0, ImHashStr(color.c_str(), 0, popup->ID));
    ImGui::ActivateItemByID(selected);
    drawControls(0);
    drawControls(0);
    Check(uiGraph.FindNode(editNode)->type == N::SetMaterialColor &&
              uiGraph.FindNode(editNode)->stringValue == color,
          "Real field menu did not select typed color");
    Check(edits.size() == 1 && edits[0].FindNode(editNode)->type == N::SetMaterialFloat,
          "Field menu selection was not one undoable edit");
    const auto selectedGraph = uiGraph.ToJson();
    for (int mode = 0; mode < 3; ++mode)
        drawControls(mode);
    Check(uiGraph.ToJson() == selectedGraph, "Material display modes changed settings");
    uiGraph = edits.front();
    Check(uiGraph.FindNode(editNode)->type == N::SetMaterialFloat, "Field menu undo failed");
    std::cout
        << "PASS: real ImGui material field selection, automatic color picker, one-edit rollback and three-mode controls\n";

    graphics->EndDraw();
    graphics->FlushGpu();
    std::cout
        << "PASS: editable red pulse runs through the shared material API and restores the original individual RGBA after waiting\n";
}
int main(int argc, char**) {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    try {
        std::cout.setf(std::ios::unitbuf);
        CPU();
        if (argc > 1)
            GPU();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
