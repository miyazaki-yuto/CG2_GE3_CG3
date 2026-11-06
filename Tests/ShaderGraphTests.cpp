#include "DirectXCommon.h"
#include "Engine.h"
#include "Graphics.h"
#include "ShaderGraphEditor.h"
#include "GameSession.h"
#include "Scene.h"
#include "ShaderManager.h"
#include "VisualScriptAuthoring.h"
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#include <crtdbg.h>
#include <d3d12sdklayers.h>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
using T = ShaderGraphEditor::NodeType;
void Check(bool value, const std::string& text) {
    if (!value)
        throw std::runtime_error(text);
}
std::string Text(const std::filesystem::path& p) {
    auto s = p.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
void Write(const std::filesystem::path& p, const std::string& s) {
    std::string error;
    Check(VisualScriptAuthoring::WriteText(Text(p), s, error), error);
}
std::string Read(const std::filesystem::path& p) {
    std::string s, error;
    Check(VisualScriptAuthoring::ReadText(Text(p), s, error), error);
    return s;
}
int main(int argc, char**) {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    try {
        std::cout.setf(std::ios::unitbuf);
        const auto dir = std::filesystem::absolute(std::filesystem::path(".local/Tests/Fixtures") /
                                                   ("shader-" + std::to_string(GetTickCount64())));
        std::filesystem::create_directories(dir);
        ShaderGraphEditor editor;
        editor.Initialize(nullptr);
        std::string error;
        Check(editor.Catalog().size() == 63, "Catalog incomplete");
        Check(!editor.Search("補間").empty() && !editor.Search("multiply").empty() &&
                  !editor.Search("掛け算").empty(),
              "Bilingual search missing");
        const auto initial = editor.Serialize();
        Check(!editor.IsDirty(), "Initial document dirty");
        Check(!editor.CanConnect(3, 3, 0, error) && !editor.CanConnect(3, 1, 0, error) &&
                  !editor.CanConnect(4, 3, 0, error),
              "Invalid/cyclic connection accepted");
        Check(editor.Serialize() == initial, "CanConnect mutated document");
        Check(!editor.Connect(2, 1, 1, error), "Nonexistent input accepted");
        Check(editor.Connect(2, 3, 0, error), error);
        Check(editor.Undo() && editor.Serialize() == initial, "Connection Undo");
        Check(editor.Redo() && editor.Undo(), "Connection Redo");
        editor.Select({1, 2, 3});
        editor.MoveSelection(19, 20, true);
        auto moved = editor.Serialize();
        Check(editor.FindNode(1)->x == 48 && editor.FindNode(1)->y == 96, "Grid snap");
        Check(editor.Undo() && editor.Serialize() == initial, "One-step multiple movement Undo");
        Check(editor.Redo() && editor.Serialize() == moved, "Movement Redo");
        editor.Undo();
        editor.Select({1, 2, 3});
        editor.CopySelection();
        editor.Paste();
        Check(editor.GetNodes().size() == 7, "Paste missing nodes");
        const auto& pasted = editor.GetNodes().back();
        Check(pasted.inputA != 1 && pasted.inputB != 2 && pasted.inputA > 4 && pasted.inputB > 4,
              "Internal connection remap");
        Check(editor.Validate(), editor.Status());
        Check(editor.Undo() && editor.Serialize() == initial, "One-step paste Undo");
        editor.Select({1, 4});
        editor.DeleteSelection();
        Check(editor.FindNode(4) && !editor.FindNode(1) && editor.FindNode(3)->inputA == 0,
              "Protected output or disconnect failed");
        Check(!editor.Validate() && !editor.Diagnostics().empty() &&
                  editor.Diagnostics()[0].nodeId == 3,
              "Node diagnostic missing");
        const auto incomplete = dir / "Incomplete.shadergraph.json";
        Check(editor.SaveGraph(incomplete), editor.Status());
        ShaderGraphEditor loaded;
        loaded.Initialize(nullptr);
        Check(loaded.LoadGraph(incomplete) && !loaded.Validate(),
              "Incomplete graph cannot roundtrip");
        editor.Undo();
        Check(editor.Serialize() == initial, "Delete Undo");
        const auto graph = dir / "Old.shadergraph.json";
        VisualScriptJson::JsonValue legacy;
        Check(VisualScriptJson::JsonParser(initial).Parse(legacy, error), error);
        legacy.object["version"].number = 1;
        for (auto& node : legacy.object["nodes"].array) {
            auto id = static_cast<int>(node.object["id"].number);
            const auto* original = editor.FindNode(id);
            for (const auto* field : {"inputA", "inputB", "inputC"}) {
                VisualScriptJson::JsonValue v;
                v.type = VisualScriptJson::JsonValue::Type::Number;
                v.number = std::string(field) == "inputA"   ? original->inputA
                           : std::string(field) == "inputB" ? original->inputB
                                                            : original->inputC;
                node.object[field] = v;
            }
        }
        Write(graph, VisualScriptJson::Dump(legacy, true));
        Check(loaded.LoadGraph(graph) && loaded.Validate(), loaded.Status());
        const auto preserved = loaded.Serialize();
        Write(graph, "{broken");
        Check(!loaded.LoadGraph(graph) && loaded.Serialize() == preserved,
              "Broken load mutated document");
        Check(!loaded.SaveGraph(graph), "External edit overwritten");
        VisualScriptJson::JsonValue cyclic;
        Check(VisualScriptJson::JsonParser(initial).Parse(cyclic, error), error);
        cyclic.object["nodes"].array[2].object["inputs"].object["A"].object["node"].number = 3;
        Write(dir / "Cycle.json", VisualScriptJson::Dump(cyclic, true));
        Check(!loaded.LoadGraph(dir / "Cycle.json") && loaded.Serialize() == preserved,
              "Cycle load mutated document");
        Check(!editor.SetValue(2, {std::numeric_limits<float>::infinity(), 0, 0, 1}),
              "Nonfinite value accepted");
        editor.Select({});
        editor.Arrange();
        Check(editor.Undo() && editor.Serialize() == initial, "Arrangement Undo");
        std::cout << "PASS: bilingual catalog, pure connection checks, batch "
                     "move/paste/delete Undo, ID remapping, old/incomplete roundtrip, "
                     "malformed/cyclic load atomicity and external-write guard\n";
        editor.Initialize(nullptr);
        const int textureRef = editor.AddNode(T::TextureReference),
                  sampleNode = editor.AddNode(T::TextureSample), uv = editor.AddNode(T::UV),
                  world = editor.AddNode(T::Normal), unpack = editor.AddNode(T::NormalUnpack);
        auto unchanged = editor.Serialize();
        Check(!editor.CanConnect(textureRef, "Value", 3, "A", error) &&
                  editor.Serialize() == unchanged,
              "Resource connection check mutated graph");
        Check(editor.Connect(textureRef, "Value", sampleNode, "Texture", error) &&
                  editor.Connect(uv, "Value", sampleNode, "UV", error),
              error);
        auto pbr = editor.GetSettings();
        pbr.domain = ShaderGraphEditor::Domain::PBR;
        editor.SetSettings(pbr);
        Check(!editor.CanConnect(world, "Value", 4, "Normal", error),
              "World/tangent normal mismatch accepted");
        Check(editor.Connect(sampleNode, "Value", unpack, "A", error) &&
                  editor.Connect(unpack, "Value", 4, "Normal", error),
              error);
        const auto links = editor.FindNode(4)->connections;
        pbr.twoSided = true;
        editor.SetSettings(pbr);
        Check(editor.FindNode(4)->connections == links, "Render settings discarded PBR links");
        Check(editor.Undo() && !editor.GetSettings().twoSided, "Settings Undo");
        ShaderManager shaders;
        std::ostringstream log;
        shaders.Initialize(log);
        int count = 0;
        for (const auto& info : ShaderGraphEditor::Catalog()) {
            // Function assets and their dynamic signatures are exercised in ShaderFunctionsTests.
            if (info.type == T::Subgraph || info.type == T::FunctionInput ||
                info.type == T::FunctionOutput)
                continue;
            editor.Initialize(nullptr);
            auto settings = editor.GetSettings();
            if (info.type == T::Surface)
                settings.domain = ShaderGraphEditor::Domain::PBR;
            if (info.type == T::PostOutput || info.type == T::SceneColor ||
                info.type == T::SceneDepth || info.type == T::ScreenUV ||
                info.type == T::LinearSceneDepth || info.type == T::OriginalSceneColor)
                settings.domain = ShaderGraphEditor::Domain::PostProcess;
            Check(editor.SetSettings(settings), "Set graph domain");
            const int id = editor.IsMainOutput(info.type) ? 4 : editor.AddNode(info.type, 0, 0);
            const int scalar = editor.AddNode(T::Float), v2 = editor.AddNode(T::Vector2),
                      v3 = editor.AddNode(T::Vector3),
                      texture = editor.AddNode(T::TextureReference);
            editor.SetValue(scalar, {.5f, 0, 0, 0});
            const auto inputs = editor.InputPins(*editor.FindNode(id));
            for (const auto& pin : inputs) {
                if (info.type == T::Surface && pin.name == "WorldNormal")
                    continue;
                int source = pin.type == ShaderGraphEditor::ValueType::Float       ? scalar
                             : pin.type == ShaderGraphEditor::ValueType::Vector2   ? v2
                             : pin.type == ShaderGraphEditor::ValueType::Vector3   ? v3
                             : pin.type == ShaderGraphEditor::ValueType::Texture2D ? texture
                                                                                   : 2;
                Check(editor.Connect(source, "Value", id, pin.name, error), error);
            }
            auto outputs = editor.OutputPins(*editor.FindNode(id));
            if (!outputs.empty()) {
                int source = id;
                std::string output = outputs[0].name;
                auto type = outputs[0].type;
                if (type == ShaderGraphEditor::ValueType::Texture2D) {
                    int sample = editor.AddNode(T::TextureSample);
                    Check(editor.Connect(source, output, sample, "Texture", error), error);
                    source = sample;
                    output = "Value";
                    type = ShaderGraphEditor::ValueType::Vector4;
                }
                if (type == ShaderGraphEditor::ValueType::Vector2 ||
                    type == ShaderGraphEditor::ValueType::Vector3) {
                    int split = editor.AddNode(T::Split), combine = editor.AddNode(T::Combine);
                    Check(editor.Connect(source, output, split, "A", error), error);
                    for (const auto* component : {"X", "Y", "Z"}) {
                        if (type == ShaderGraphEditor::ValueType::Vector2 &&
                            std::string(component) == "Z")
                            continue;
                        Check(editor.Connect(split, component, combine, component, error), error);
                    }
                    source = combine;
                    output = "Value";
                }
                const auto outputPin =
                    settings.domain == ShaderGraphEditor::Domain::PBR ? "BaseColor" : "Color";
                Check(editor.Connect(source, output, 4, outputPin, error), error);
            }
            auto source = editor.GenerateShader(error);
            Check(!source.empty(), std::string(info.name) + ": " + error);
            auto file = dir / (std::string(info.name) + ".PS.hlsl");
            Write(file, source);
            if (!shaders.LoadShader(file.wstring(),
                                    settings.domain == ShaderGraphEditor::Domain::PostProcess
                                        ? L"cs_6_0"
                                        : L"ps_6_0",
                                    log))
                throw std::runtime_error(log.str() + shaders.GetLastError());
            if (settings.domain == ShaderGraphEditor::Domain::PostProcess) {
                source = editor.GenerateComputeShader(error);
                Check(!source.empty(), error);
                file = dir / (std::string(info.name) + ".CS.hlsl");
                Write(file, source);
                if (!shaders.LoadShader(file.wstring(), L"cs_6_0", log))
                    throw std::runtime_error(log.str() + shaders.GetLastError());
            } else {
                source = editor.GenerateVertexShader(error);
                Check(!source.empty(), error);
                file = dir / (std::string(info.name) + ".VS.hlsl");
                Write(file, source);
                if (!shaders.LoadShader(file.wstring(), L"vs_6_0", log))
                    throw std::runtime_error(log.str() + shaders.GetLastError());
                source = editor.GenerateShadowShader(error);
                Check(!source.empty(), error);
                file = dir / (std::string(info.name) + ".Shadow.PS.hlsl");
                Write(file, source);
                if (!shaders.LoadShader(file.wstring(), L"ps_6_0", log))
                    throw std::runtime_error(log.str() + shaders.GetLastError());
            }
            ++count;
        }
        for (int example = 0; example < 7; ++example) {
            editor.Initialize(nullptr);
            auto original = editor.Serialize();
            editor.CreateExample(example);
            Check(editor.Validate(), editor.Status());
            auto generated = editor.GenerateShader(error);
            auto file = dir / ("Example" + std::to_string(example) + ".hlsl");
            Write(file, generated);
            Check(shaders.LoadShader(file.wstring(), example == 2 ? L"cs_6_0" : L"ps_6_0", log) !=
                      nullptr,
                  shaders.GetLastError());
            if (example < 2) {
                generated = editor.GenerateVertexShader(error);
                file = dir / ("Example" + std::to_string(example) + ".VS.hlsl");
                Write(file, generated);
                Check(shaders.LoadShader(file.wstring(), L"vs_6_0", log) != nullptr,
                      shaders.GetLastError());
            }
            Check(editor.Undo() && editor.Serialize() == original,
                  "Example replacement was not one Undo operation");
        }
        editor.Initialize(nullptr);
        auto postSettings = editor.GetSettings();
        postSettings.domain = ShaderGraphEditor::Domain::PostProcess;
        editor.SetSettings(postSettings);
        auto postSource = editor.GenerateComputeShader(error);
        Check(!postSource.empty(), error);
        Write(dir / "DefaultPost.CS.hlsl", postSource);
        Check(shaders.LoadShader((dir / "DefaultPost.CS.hlsl").wstring(), L"cs_6_0", log) !=
                  nullptr,
              shaders.GetLastError());
        const int postRef = editor.AddNode(T::TextureReference),
                  postSample = editor.AddNode(T::TextureSample);
        Check(editor.Connect(postRef, "Value", postSample, "Texture", error) &&
                  editor.Connect(postSample, "Value", 4, "Color", error),
              error);
        postSource = editor.GenerateComputeShader(error);
        Write(dir / "TexturePost.CS.hlsl", postSource);
        Check(shaders.LoadShader((dir / "TexturePost.CS.hlsl").wstring(), L"cs_6_0", log) !=
                  nullptr,
              shaders.GetLastError());
        Scene clock;
        clock.SetRuntimeUpdateEnabled(true);
        clock.Update(.125f);
        Check(std::abs(clock.GetGameSession()->shaderTime - .125f) < .0001f, "Game shader clock");
        clock.GetGameSession()->Pause();
        clock.Update(.5f);
        Check(std::abs(clock.GetGameSession()->shaderTime - .125f) < .0001f,
              "Paused shader clock advanced");
        clock.GetGameSession()->RequestFrameStep();
        clock.Update(.5f);
        Check(std::abs(clock.GetGameSession()->shaderTime - (.125f + 1.f / 60)) < .0001f,
              "Stepped shader clock");
        editor.Initialize(nullptr);
        int last = 2;
        for (int i = 0; i < 100; ++i) {
            const int id = editor.AddNode(T::Add);
            Check(editor.Connect(last, id, 0, error) && editor.Connect(last, id, 1, error), error);
            last = id;
        }
        Check(editor.Connect(last, 4, 0, error), error);
        auto source = editor.GenerateShader(error);
        Check(!source.empty() && source.size() < 40000, "Shared dependency expands exponentially");
        editor.Initialize(nullptr);
        for (int i = 0; i < 16; ++i)
            editor.AddNode(T::Float);
        Check(!editor.Validate(), "Parameter buffer overflow accepted");
        std::cout << "PASS: all " << count
                  << " node shaders compile with DXC; source sharing and parameter "
                     "budget checks\n";
        if (argc > 1) {
            Engine engine;
            engine.Initialize(GetModuleHandle(nullptr), SW_HIDE);
            auto* g = engine.GetGraphics();
            auto* dx = g->Renderer().Device().dx;
            Microsoft::WRL::ComPtr<ID3D12InfoQueue> queue;
            dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&queue));
            if (queue) {
                queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, FALSE);
                queue->ClearStoredMessages();
            }
            editor.Initialize(g);
            editor.SetGraphName("EditorGraphTest");
            Check(editor.SaveGraph(dir / "EditorGraphTest.shadergraph.json"), editor.Status());
            Check(editor.SaveAndCompile(), editor.Status());
            Check(g->GetShaderManager()->GetMaterialPipelineState("EditorGraphTest") != nullptr,
                  "Material PSO missing");
            const auto generation = g->GetShaderManager()->GetShaderGeneration("EditorGraphTest");
            Check(editor.SetValue(2, {.1f, .2f, .3f, 1}), "Edit color");
            Check(editor.Compile() &&
                      g->GetShaderManager()->GetShaderGeneration("EditorGraphTest") == generation,
                  "Compile-only changed installed material");
            Write(dir / "EditorGraphTest.shader.json",
                  Read(dir / "EditorGraphTest.shader.json") + " ");
            Check(!editor.SaveAndCompile() &&
                      g->GetShaderManager()->GetShaderGeneration("EditorGraphTest") == generation,
                  "External definition overwritten");
            for (int i = 0; i < 3; ++i) {
                g->BeginDraw();
                ImGui::SetNextWindowPos(ImVec2(0, 0));
                ImGui::SetNextWindowSize(ImVec2(1000, 650));
                editor.Draw();
                g->EndDraw();
            }
            g->FlushGpu();
            if (queue)
                for (UINT64 i = 0; i < queue->GetNumStoredMessages(); ++i) {
                    SIZE_T bytes = 0;
                    queue->GetMessage(i, nullptr, &bytes);
                    std::vector<uint8_t> storage(bytes);
                    auto* m = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
                    queue->GetMessage(i, m, &bytes);
                    Check(m->Severity != D3D12_MESSAGE_SEVERITY_ERROR &&
                              m->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION,
                          m->pDescription);
                }
            std::cout << "PASS: installed material PSO, compile-only isolation, "
                         "generated-file conflict guard and real editor UI rendering "
                         "without D3D12 errors\n";
        } else {
            ImGui::CreateContext();
            auto& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = ImVec2(1280, 720);
            io.DeltaTime = 1.f / 60;
            unsigned char* pixels;
            int w, h;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
            editor.Initialize(nullptr);
            auto frame = [&]() {
                ImGui::NewFrame();
                ImGui::SetNextWindowPos(ImVec2(0, 0));
                ImGui::SetNextWindowSize(ImVec2(1200, 700));
                editor.Draw();
                ImGui::Render();
            };
            frame();
            frame();
            ImGuiWindow* canvas = nullptr;
            for (auto* window : ImGui::GetCurrentContext()->Windows)
                if (std::string(window->Name).find("ShaderGraphCanvas") != std::string::npos)
                    canvas = window;
            Check(canvas != nullptr, "Canvas window missing");
            ImGui::FocusWindow(canvas);
            io.AddMousePosEvent(canvas->Pos.x + canvas->Size.x - 30,
                                canvas->Pos.y + canvas->Size.y - 30);
            frame();
            io.AddKeyEvent(ImGuiKey_Tab, true);
            frame();
            io.AddKeyEvent(ImGuiKey_Tab, false);
            frame();
            frame();
            io.AddInputCharactersUTF8("減算");
            frame();
            frame();
            io.AddKeyEvent(ImGuiKey_Enter, true);
            frame();
            io.AddKeyEvent(ImGuiKey_Enter, false);
            frame();
            Check(editor.GetNodes().size() == 5 && editor.GetNodes().back().type == T::Subtract,
                  "Tab/search/Enter did not add the matching node");
            Check(editor.Undo() && editor.GetNodes().size() == 4, "Search addition Undo");

            ImGui::FocusWindow(canvas);
            const ImVec2 header(canvas->DC.CursorStartPos.x + 24 + 32 + 24,
                                canvas->DC.CursorStartPos.y + 24 + 80 + 14);
            io.AddMousePosEvent(header.x, header.y);
            frame();
            io.AddKeyEvent(ImGuiMod_Ctrl, true);
            io.AddMouseWheelEvent(0, 1);
            frame();
            io.AddKeyEvent(ImGuiMod_Ctrl, false);
            frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            frame();
            io.AddMousePosEvent(header.x + 40, header.y + 40);
            frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            frame();
            Check(editor.FindNode(1)->x == 64 && editor.FindNode(1)->y == 112,
                  "Zoomed mouse drag did not use canvas units/grid snap");
            Check(editor.Undo() && editor.FindNode(1)->x == 32 && editor.FindNode(1)->y == 80,
                  "Mouse drag was not one Undo operation");
            std::cout << "PASS: real ImGui Tab search, Japanese query, Enter "
                         "addition and Undo\n";
            ImGui::DestroyContext();
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
