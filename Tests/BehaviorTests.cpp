#include "AssetManager.h"
#include "BehaviorModel.h"
#include "Graphics.h"
#include "TransformComponent.h"
#include "VisualScriptEdit.h"
#include <algorithm>
#include <filesystem>
void UI();
void GPU();
#include "CharacterMotorComponent.h"
#include "GameObject.h"
#include "PrimitiveRendererComponent.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptComponent.h"
#include "VisualScriptRuntime.h"
#include <crtdbg.h>
#include <iostream>
using N = VisualScriptNodeType;
using namespace VisualScriptJson;
void Check(bool ok, const std::string &error) {
    if (!ok)
        throw std::runtime_error(error);
}

void More() {
    std::string error;
    Scene scene;
    scene.SetRuntimeUpdateEnabled(true);
    auto &owner = scene.CreateGameObject("Target");
    auto *renderer = owner.AddComponent<PrimitiveRendererComponent>(
        nullptr, PrimitiveRendererComponent::PrimitiveType::Sphere, -1);
    const Vector4 original{.2f, .5f, .8f, .7f};
    renderer->SetColor(original);
    auto *script = owner.AddComponent<VisualScriptComponent>();
    auto &graph = script->GetGraph();
    graph.Clear();
    int call = 0;
    Check(Behaviors::AddPreset(graph, 1, call, error), error);
    const auto definition = graph.FindNode(call)->behaviorId;
    const int second = graph.AddBehaviorCall(*graph.FindBehavior(definition)).id;
    auto blue = Array();
    blue.array = {Number(0), Number(0), Number(1)};
    graph.FindNode(second)->behaviorOverrides["color"] = blue;
    graph.FindNode(second)->behaviorOverrides["duration"] = Number(.3);
    const int event = graph.AddNode(N::EventCustom).id;
    graph.FindNode(event)->stringValue = "Second";
    Check(graph.Connect(event, 0, second, 0), "Second event connection");
    script->Start();
    script->ReceiveCustomEvent("Damage", 0, &owner);
    script->UpdateBehaviors(0);
    script->UpdateBehaviors(.03f);
    script->ReceiveCustomEvent("Second", 0, &owner);
    script->UpdateBehaviors(0);
    Check(renderer->GetColor().z == 1, "Second call failed");
    script->UpdateBehaviors(.1f);
    Check(renderer->GetColor().z == 1 && renderer->GetColor().x == 0,
          "Ending first call overwrote second");
    script->UpdateBehaviors(.21f);
    Check(renderer->GetColor().x == original.x && renderer->GetColor().w == original.w,
          "Second call resurrected first overlay");
    for (int repeat = 0; repeat < 3; ++repeat) {
        graph.FindNode(call)->behaviorRepeat = repeat;
        script->Start();
        script->ReceiveCustomEvent("Damage", 0, &owner);
        script->UpdateBehaviors(0);
        script->UpdateBehaviors(.05f);
        script->ReceiveCustomEvent("Damage", 0, &owner);
        script->UpdateBehaviors(0);
        script->UpdateBehaviors(.08f);
        Check((renderer->GetColor().x == 1) == (repeat != 1),
              "Restart/ignore/extend policy failed");
        script->UpdateBehaviors(.25f);
        Check(renderer->GetColor().x == original.x, "Repeated effect did not finish");
    }
    graph.FindNode(call)->behaviorRepeat = 1;
    auto *d = graph.FindBehavior(definition);
    const int moved = d->graph.AddNode(N::SetPosition).id;
    d->graph.FindNode(moved)->vectorValue = {10, 0, 0};
    Check(d->graph.Connect(4, 0, moved, 0), "Cancel graph connection");
    script->Start();
    script->ReceiveCustomEvent("Damage", 0, &owner);
    script->UpdateBehaviors(0);
    script->OnDisable();
    Check(owner.GetTransform().GetPosition().x == 10 && renderer->GetColor().x == original.x,
          "Cancel phase or finally cleanup failed");
    auto saved = graph.ToJson();
    d = graph.FindBehavior(definition);
    for (auto &p : d->parameters)
        if (p.id == "color")
            p.name = "被弾色";
    Behaviors::Synchronize(*d);
    graph.RefreshBehaviorSignatures();
    Check(graph.FindNode(second)->behaviorOverrides.contains("color"),
          "Rename lost fixed-ID override");
    for (auto &p : d->parameters)
        if (p.id == "color") {
            p.kind = BehaviorParameter::Kind::Float;
            p.defaultValue = Number(.5);
            p.bindings.clear();
        }
    Behaviors::Synchronize(*d);
    graph.RefreshBehaviorSignatures();
    Check(graph.FindNode(second)->behaviorOverrides.at("color").type == JsonValue::Type::Array,
          "Type change erased unapplied setting");
    script->Start();
    script->ReceiveCustomEvent("Second", 0, &owner);
    script->UpdateBehaviors(0);
    Check(!script->GetBehaviorStatus().at(second).warnings.empty(), "Unapplied value not reported");
    script->OnDisable();
    Check(graph.LoadFromJson(saved, error), error);
    d = graph.FindBehavior(definition);
    const int source = graph.AddNode(N::FloatValue).id;
    graph.FindNode(source)->floatValue = .5;
    int alpha = -1;
    for (int i = 0; i < static_cast<int>(graph.FindNode(call)->functionInputs.size()); ++i)
        if (graph.FindNode(call)->functionInputs[i].id == "alpha")
            alpha = i + 2;
    Check(alpha >= 0 && graph.Connect(source, 0, call, alpha), "Public input connection");
    std::reverse(d->parameters.begin(), d->parameters.end());
    graph.RefreshBehaviorSignatures();
    int newAlpha = -1;
    for (int i = 0; i < static_cast<int>(graph.FindNode(call)->functionInputs.size()); ++i)
        if (graph.FindNode(call)->functionInputs[i].id == "alpha")
            newAlpha = i + 2;
    Check(graph.FindInputLink(call, newAlpha) &&
              graph.FindInputLink(call, newAlpha)->sourceNodeId == source,
          "Port reorder lost connection");
    script->Start();
    script->ReceiveCustomEvent("Damage", 0, &owner);
    script->UpdateBehaviors(0);
    Check(renderer->GetColor().w == .5f, "Connected value did not override default");
    script->OnDisable();

    script->Start();
    script->ReceiveCustomEvent("Damage", 0, &owner);
    script->UpdateBehaviors(0);
    renderer->SetColor({.3f, .4f, .5f, .6f});
    script->OnDisable();
    Check(renderer->GetColor().x == .3f && renderer->GetColor().w == .6f,
          "Cancel erased unrelated later renderer change");
    renderer->SetColor(original);
    // Restart emits the cancelled output once, with the old instance already cleaned up.
    auto &cancelled = graph.AddVariable(VisualScriptValueType::Float);
    cancelled.name = "Cancelled";
    const int mark = graph.AddNode(N::SetFloatVariable).id;
    graph.FindNode(mark)->stringValue = "Cancelled";
    graph.FindNode(mark)->floatValue = 1;
    graph.Connect(call, 2, mark, 0);
    graph.FindNode(call)->behaviorRepeat = 0;
    script->Start();
    script->ReceiveCustomEvent("Damage", 0, &owner);
    script->UpdateBehaviors(0);
    script->ReceiveCustomEvent("Damage", 0, &owner);
    script->UpdateBehaviors(0);
    Check(script->GetRuntimeVariables().at("Cancelled").number == 1,
          "Restart did not emit cancellation output");
    script->OnDisable();

    Scene brokenScene;
    brokenScene.SetRuntimeUpdateEnabled(true);
    auto &brokenObject = brokenScene.CreateGameObject("No renderer");
    auto *brokenScript = brokenObject.AddComponent<VisualScriptComponent>();
    int brokenCall = 0;
    Check(Behaviors::AddPreset(brokenScript->GetGraph(), 1, brokenCall, error), error);
    const auto brokenDefinition = brokenScript->GetGraph().FindNode(brokenCall)->behaviorId;
    brokenScript->Start();
    brokenScript->ReceiveCustomEvent("Damage", 0, &brokenObject);
    brokenScript->UpdateBehaviors(0);
    bool precise = false;
    for (const auto &entry : brokenScript->GetRuntimeErrors())
        if (entry.graphId == brokenDefinition && entry.nodeId > 4 && !entry.callStack.empty())
            precise = true;
    Check(precise, "Begin failure lost internal node and call diagnostics");
    // Preview lock prevents otherwise valid global side effects.
    VisualScriptGraph preview;
    preview.Clear();
    const int start = preview.AddNode(N::EventStart).id,
              set = preview.AddNode(N::SetSharedFloat).id;
    preview.FindNode(set)->stringValue = "Score";
    preview.Connect(start, 0, set, 0);
    VisualScriptRuntime runtime;
    runtime.ResetVariables(preview);
    runtime.SetPreviewMode(true);
    Check(!runtime.ExecuteEvent(preview, N::EventStart, owner, nullptr, 0, error),
          "Preview executed global mutation");
    // A complete sample library cannot contain ambiguous lifecycle entries or duplicate
    // definitions.
    VisualScriptGraph valid;
    int c = 0;
    Check(Behaviors::AddPreset(valid, 0, c, error), error);
    auto serialized = JsonValue{};
    Check(JsonParser(valid.ToJson()).Parse(serialized, error), error);
    serialized.object["behaviors"].array.push_back(serialized.object["behaviors"].array.front());
    VisualScriptGraph invalid;
    Check(!invalid.LoadFromJson(Dump(serialized), error), "Duplicate definition accepted");
    std::cout << "PASS: independent calls, nested overlay cleanup, restart/ignore/extend, cancel "
                 "graph, published IDs/reorder/types, wired values and preview mutation guard\n";
}
void API() {
    std::string error;
    VisualScriptGraph source;
    int call = 0;
    Check(Behaviors::AddPreset(source, 1, call, error), error);
    auto definition = *source.FindBehavior(source.FindNode(call)->behaviorId);
    VisualScriptGraph graph;
    const int start = graph.AddNode(N::EventStart).id;
    EngineAPI::VisualScriptEdit edit(graph);
    auto values = Object();
    values.object["duration"] = Number(.05);
    edit.DefineBehavior(definition)
        .InGraph(definition.id)
        .AddNode("internalValue", N::FloatValue)
        .InGraph()
        .CallBehavior("feedback", definition.id)
        .Set("feedback", "Overrides", values)
        .Connect({start, VisualScriptAuthoring::GetPinName(
                             N::EventStart, VisualScriptGraph::PinDirection::Output, 0)},
                 {"feedback", "Execution"});
    const auto before = graph.ToJson();
    VisualScriptAuthoring::Preview preview;
    Check(edit.Preview(graph, preview, error), error);
    Check(graph.ToJson() == before, "Preview mutated graph");
    Check(VisualScriptAuthoring::Apply(graph, preview, error), error);
    Check(graph.GetBehaviors().size() == 1 && graph.FindGraph(definition.id)->GetNodes().size() ==
                                                  definition.graph.GetNodes().size() + 1,
          "Shared C++ authoring did not edit the internal graph");
    graph.AddNode(N::FloatValue);
    Check(!VisualScriptAuthoring::Apply(graph, preview, error), "Stale authoring preview applied");
    JsonValue catalog;
    Check(JsonParser(VisualScriptAuthoring::ExportCatalog()).Parse(catalog, error), error);
    Check(catalog.Find("behaviorDefinitionSchema") != nullptr, "Behavior schema not exported");
    const auto &choices = catalog.Find("patchSchema")
                              ->Find("properties")
                              ->Find("operations")
                              ->Find("items")
                              ->Find("oneOf")
                              ->array;
    bool declared = false;
    for (const auto &c : choices)
        if (const auto *properties = c.Find("properties"))
            if (const auto *op = properties->Find("op"))
                if (const auto *name = op->Find("const"))
                    if (name->string == "call_behavior")
                        declared = true;
    Check(declared, "Common authoring schema does not describe behavior calls");
    std::cout << "PASS: shared C++/AI definition/call/settings API, change preview, conflict "
                 "rejection and schemas\n";
}
void WriteSamples(const std::string &root) {
    std::filesystem::create_directories(root);
    Graphics graphics;
    AssetManager assets;
    Check(assets.Initialize(&graphics, root), "Sample asset registry");
    std::string error;
    const char *names[] = {"SprintScreenBlur", "DamageFlash", "AttackFeedback"};
    for (int p = 0; p < 3; ++p) {
        const auto path = std::filesystem::path(root) / (std::string(names[p]) + ".vscript");
        if (!std::filesystem::exists(path)) {
            VisualScriptGraph sample;
            int call = 0;
            Check(Behaviors::AddPreset(sample, p, call, error), error);
            VisualScriptGraph library;
            library.GetBehaviors().push_back(
                *sample.FindBehavior(sample.FindNode(call)->behaviorId));
            Check(library.Save(path.generic_string(), error), error);
        }
        Check(!assets.ImportVisualScript(path.generic_string(), &error).empty(), error);
    }
    std::cout << "PASS: three reusable .vscript libraries and GUID metadata created\n";
}
int main(int argc, char **argv) {
    std::cout.setf(std::ios::unitbuf);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    try {
        if (argc > 2 && std::string(argv[1]) == "--write-samples") {
            WriteSamples(argv[2]);
            return 0;
        }
        std::string error;
        for (int p = 0; p < 3; ++p) {
            std::cout << "Preset " << p << " build\n";
            VisualScriptGraph graph;
            int call = 0;
            Check(Behaviors::AddPreset(graph, p, call, error), error);
            std::cout << "Preset serialize\n";
            VisualScriptGraph loaded;
            Check(loaded.LoadFromJson(graph.ToJson(), error), error);
            Check(VisualScriptAuthoring::Validate(loaded).empty(), "Preset validation failed");
            Check(graph.ToJson() == loaded.ToJson(), "Round trip changed behavior");
        }
        std::cout << "BEGIN lifecycle\n";
        More();
        std::cout << "BEGIN API\n";
        API();
        std::cout << "BEGIN UI\n";
        UI();
        if (argc > 1 && std::string(argv[1]) == "--gpu")
            GPU();
        std::cout
            << "PASS: editable behavior presets and deterministic lifecycle regression suite\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
#include "VisualScriptEditor.h"
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
void UI() {
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1800, 1800};
    io.DeltaTime = 1.f / 60;
    unsigned char *pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    Scene scene;
    auto &owner = scene.CreateGameObject("Purpose editor");
    auto *component = owner.AddComponent<VisualScriptComponent>();
    auto &graph = component->GetGraph();
    graph.Clear();
    std::string error;
    int call = 0;
    Check(Behaviors::AddPreset(graph, 2, call, error), error);
    graph.FindNode(call)->x = 20;
    graph.FindNode(call)->y = 20;
    for (auto &node : graph.GetNodes())
        if (node.type == N::EventCustom) {
            node.x = 900;
            node.y = 20;
        }
    VisualScriptEditor editor;
    const auto draw = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({1700, 1700});
        editor.Draw(&owner);
        ImGui::Render();
    };
    draw();
    draw();
    ImGuiWindow *canvas = nullptr;
    for (auto *window : ImGui::GetCurrentContext()->Windows)
        if (std::string(window->Name).find("VisualScriptCanvas") != std::string::npos)
            canvas = window;
    Check(canvas != nullptr, "Behavior editor canvas missing");
    ImGui::FocusWindow(canvas);
    const auto nodeSeed = ImHashData(&call, sizeof(call), canvas->ID),
               fieldSeed = ImHashStr("soundEnabled", 0, nodeSeed);
    ImGui::ActivateItemByID(ImHashStr("###Value", 0, fieldSeed));
    draw();
    draw();
    Check(graph.FindNode(call)->behaviorOverrides.contains("soundEnabled") &&
              graph.FindNode(call)->behaviorOverrides.at("soundEnabled").boolean,
          "Real purpose checkbox did not change the override");
    ImGui::FocusWindow(canvas);
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_Z, true);
    draw();
    io.AddKeyEvent(ImGuiKey_Z, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    draw();
    Check(!graph.FindNode(call)->behaviorOverrides.contains("soundEnabled"),
          "One Undo did not restore purpose setting");
    const auto original = graph.ToJson();
    ImGui::ActivateItemByID(ImHashStr("###OpenBehavior", 0, nodeSeed));
    draw();
    draw();
    Check(graph.ToJson() == original, "Opening internal graph changed authored data");
    const auto *body = graph.FindGraph(graph.FindNode(call)->behaviorId);
    Check(body && body->GetNodes().size() > 4, "Editable internal graph missing");
    for (auto mode : {VisualScriptEditor::EditMode::Simple, VisualScriptEditor::EditMode::Standard,
                      VisualScriptEditor::EditMode::Detailed}) {
        editor.SetEditMode(mode);
        draw();
        draw();
    }
    Check(graph.ToJson() == original, "View modes changed purpose data");
    ImGui::DestroyContext();
    std::cout << "PASS: actual ImGui public setting, one Undo, internal graph opening and "
                 "view-only modes\n";
}

#include "BehaviorGpuTests.h"
