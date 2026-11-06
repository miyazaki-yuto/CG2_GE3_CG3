#include "ShaderGraphEditor.h"
#include "ShaderParameterControls.h"
#include "VisualScriptAuthoring.h"
#include "EditorMaterialAssets.h"
#include "MaterialAssetService.h"
#include "AssetManager.h"
#include "Engine.h"
#include "Graphics.h"
#include "DirectXCommon.h"
#include "Model.h"
#include "Material.h"
#include "ModelRendererComponent.h"
#include "TransformComponent.h"
#include "Scene.h"
#include <cstring>
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#include <crtdbg.h>
#include <d3d12sdklayers.h>
#include <cmath>
#include <iostream>
using E = ShaderGraphEditor;
using T = E::NodeType;
void Check(bool ok, const std::string& message) {
    if (!ok)
        throw std::runtime_error(message);
}
ImGuiID InputId(ImGuiWindow* window, const std::string& property, int component, const char* label,
                bool detail) {
    auto seed = ImHashStr(property.c_str(), 0, window->ID);
    if (detail)
        seed = ImHashStr("精密入力###Precise", 0, seed);
    if (component >= 0)
        seed = ImHashData(&component, sizeof(component), seed);
    return ImHashStr(label, 0, seed);
}
ImGuiWindow* Child(const char* parent, const char* part) {
    for (auto* window : ImGui::GetCurrentContext()->Windows)
        if (std::string(window->Name).find(parent) != std::string::npos &&
            std::string(window->Name).find(part) != std::string::npos)
            return window;
    return nullptr;
}
void Type(ImGuiWindow* window, ImGuiID id, const char* text, const std::function<void()>& frame,
          const std::function<void()>& beforeEnter = {}) {
    auto& io = ImGui::GetIO();
    ImGui::FocusWindow(window);
    ImGui::ActivateItemByID(id);
    ImGui::GetCurrentContext()->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
    frame();
    Check(ImGui::GetInputTextState(id) != nullptr, "Numeric/text input was not activated");
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_A, true);
    frame();
    io.AddKeyEvent(ImGuiKey_A, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    frame();
    io.AddInputCharactersUTF8(text);
    frame();
    if (beforeEnter)
        beforeEnter();
    io.AddKeyEvent(ImGuiKey_Enter, true);
    frame();
    io.AddKeyEvent(ImGuiKey_Enter, false);
    frame();
}
void CPU() {
    std::array<float, 4> value{4, 2, .25f, .37f};
    std::string error;
    Check(ShaderParameterControls::ToHex(value) == "#FFFF405E" && value[0] == 4,
          "HEX display normalized HDR data");
    Check(ShaderParameterControls::ParseHex("#123456", value, error) && value[0] == 18 / 255.f &&
              value[3] == .37f,
          "6-digit HEX alpha");
    Check(ShaderParameterControls::ParseHex("ff804020", value, error) && value[0] == 1 &&
              value[3] == 32 / 255.f,
          "8-digit HEX");
    const auto unchanged = value;
    for (const auto* invalid : {"", "#GG4455", "12345", "123456789", "#00000Z"})
        Check(!ShaderParameterControls::ParseHex(invalid, value, error) && value == unchanged,
              "Invalid HEX modified color");
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1600, 1700};
    io.DeltaTime = 1.f / 60;
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    E graph;
    graph.Initialize(nullptr);
    graph.CreatePreset(E::Preset::Basic);
    graph.SetEditMode(E::EditMode::Simple);
    const auto frame = [&]() {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({1300, 1600});
        graph.Draw();
        ImGui::Render();
    };
    frame();
    frame();
    auto* window = Child("Shader Graph", "EasyParameters");
    Check(window != nullptr, "Easy controls not drawn");
    const auto initial = graph.Serialize();
    const auto number = graph.FindNode(4)->propertyId, color = graph.FindNode(2)->propertyId;
    Type(window, InputId(window, number, 0, "数値", false), "1.2345678e-7", frame);
    const auto tiny = graph.FindNode(4)->value[0];
    Check(tiny == 1.2345678e-7f, "Scientific precision was rounded");
    Check(graph.Undo() && graph.Serialize() == initial && graph.Redo() &&
              graph.FindNode(4)->value[0] == tiny,
          "Numeric edit was not one Undo/Redo");
    // Choosing a fine drag scale changes the view only; the + button then uses that scale.
    const auto beforePrecision = graph.Serialize();
    const auto combo = ImHashStr("ドラッグの細かさ###ParameterPrecision", 0, window->ID);
    ImGui::FocusWindow(window);
    ImGui::ActivateItemByID(combo);
    frame();
    auto* popup = ImGui::FindWindowByName("##Combo_00");
    Check(popup != nullptr, "Precision menu");
    const int index = 4;
    const auto choice =
        ImHashStr("極細（1/10000）", 0, ImHashData(&index, sizeof(index), popup->ID));
    ImGui::ActivateItemByID(choice);
    frame();
    frame();
    Check(graph.Serialize() == beforePrecision, "Precision preference changed authored data");
    const auto numeric = InputId(window, number, 0, "数値", false);
    ImGui::FocusWindow(window);
    ImGui::ActivateItemByID(ImHashStr("+", 0, numeric));
    frame();
    frame();
    Check(std::abs(graph.FindNode(4)->value[0] -
                   (tiny + graph.FindNode(4)->presentation.step * .0001f)) < 1e-12f,
          "Fine step ignored");
    Check(graph.Undo() && graph.Serialize() == beforePrecision, "Fine step Undo");
    const auto beforeColor = graph.Serialize();
    Type(window, InputId(window, color, 0, "R", true), "5.125", frame);
    Check(graph.FindNode(2)->value[0] == 5.125f, "HDR input was clamped");
    Check(graph.Undo() && graph.Serialize() == beforeColor && graph.Redo(), "HDR edit Undo");
    frame();
    Check(graph.FindNode(2)->value[0] == 5.125f, "HDR value changed during redraw");
    const auto beforeBrightness = graph.Serialize();
    const auto colorSeed = ImHashStr(color.c_str(), 0, window->ID),
               details = ImHashStr("精密入力###Precise", 0, colorSeed);
    ImGui::FocusWindow(window);
    ImGui::ActivateItemByID(ImHashStr("明るさ ×2", 0, details));
    frame();
    frame();
    Check(graph.FindNode(2)->value[0] == 10.25f && graph.FindNode(2)->value[3] == 1,
          "HDR brightness changed hue/alpha or clamped");
    Check(graph.Undo() && graph.Serialize() == beforeBrightness, "Brightness Undo");
    const auto beforeHex = graph.Serialize();
    Type(window, InputId(window, color, -1, "HEX###Hex", true), "#1256AB80", frame,
         [&]() { Check(graph.Serialize() == beforeHex, "HEX changed color before Enter"); });
    Check(graph.FindNode(2)->value[0] == 18 / 255.f && graph.FindNode(2)->value[3] == 128 / 255.f,
          "HEX input/alpha");
    Check(graph.Undo() && graph.Serialize() == beforeHex && graph.Redo(), "HEX was not one Undo");
    const auto beforeInvalid = graph.Serialize();
    Type(window, InputId(window, color, -1, "HEX###Hex", true), "#NOTHEX", frame);
    Check(graph.Serialize() == beforeInvalid, "Invalid HEX modified graph");
    Type(window, InputId(window, number, 0, "数値", false), "1e1000", frame);
    Check(graph.Serialize() == beforeInvalid, "Nonfinite input modified graph");
    Type(window, InputId(window, number, 0, "数値", false), "2", frame);
    Check(graph.FindNode(4)->value[0] == 1, "Declared range not enforced");
    const auto saved = std::filesystem::absolute(
        ".local/Tests/Precision-" + std::to_string(GetTickCount64()) + ".shadergraph.json");
    Check(graph.SaveGraph(saved), graph.Status());
    E loaded;
    loaded.Initialize(nullptr);
    Check(loaded.LoadGraph(saved) && loaded.Serialize() == graph.Serialize(),
          "Precise color/number persistence");
    graph.CreatePreset(E::Preset::Toon);
    frame();
    frame();
    window = Child("Shader Graph", "EasyParameters");
    auto find = [&](const char* name) {
        for (const auto& n : graph.GetNodes())
            if (n.name == name)
                return n.id;
        throw std::runtime_error(std::string("Missing control ") + name);
    };
    const int toonColor = find("ベースの色");
    const auto toonIdentity = graph.FindNode(toonColor)->propertyId;
    const auto beforeToon = graph.Serialize();
    Type(window, InputId(window, toonIdentity, -1, "HEX###Hex", true), "#E6331A", frame);
    Check(graph.FindNode(toonColor)->value[0] == 230 / 255.f &&
              graph.FindNode(toonColor)->value[1] == 51 / 255.f,
          "Easy Toon HEX palette did not update");
    Check(graph.Undo() && graph.Serialize() == beforeToon, "Toon palette edit was not one Undo");
    graph.CreatePreset(E::Preset::Rim);
    frame();
    frame();
    window = Child("Shader Graph", "EasyParameters");
    const int rim = find("リムの色");
    const auto rimIdentity = graph.FindNode(rim)->propertyId;
    const float unused = graph.FindNode(rim)->value[3];
    Type(window, InputId(window, rimIdentity, -1, "HEX###Hex", true), "#336699", frame);
    Check(graph.FindNode(rim)->value[0] == 51 / 255.f &&
              graph.FindNode(rim)->value[2] == 153 / 255.f &&
              graph.FindNode(rim)->value[3] == unused,
          "Float3 color control changed unused alpha or failed RGB update");
    ImGui::DestroyContext();
    std::cout
        << "PASS: atomic HEX parsing, scientific precision, HDR/alpha controls, real Toon/Rim easy-mode inputs, one-edit Undo/Redo, ranges and save/load\n";
}
std::vector<uint8_t> ReadPalette(Graphics& graphics,
                                 const std::shared_ptr<Rendering::RenderTexture>& texture) {
    auto* dx = graphics.Renderer().Device().dx;
    auto* commands = dx->GetCommandList();
    const auto desc = texture->native->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes = 0;
    dx->GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    auto readback = graphics.Renderer().Device().resources.Buffer(
        bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_HEAP_TYPE_READBACK);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {texture->native.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                          D3D12_RESOURCE_STATE_COPY_SOURCE};
    commands->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = texture->native.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.pResource = readback.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = footprint;
    commands->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    commands->ResourceBarrier(1, &barrier);
    graphics.EndDraw();
    graphics.FlushGpu();
    graphics.BeginDraw();
    void* data = nullptr;
    Check(SUCCEEDED(readback->Map(0, nullptr, &data)), "Palette readback");
    std::vector<uint8_t> result(static_cast<size_t>(desc.Width) * desc.Height * 4);
    for (UINT y = 0; y < desc.Height; ++y)
        std::memcpy(result.data() + static_cast<size_t>(y) * desc.Width * 4,
                    static_cast<const uint8_t*>(data) + footprint.Offset +
                        static_cast<size_t>(y) * footprint.Footprint.RowPitch,
                    static_cast<size_t>(desc.Width) * 4);
    readback->Unmap(0, nullptr);
    return result;
}
void GPU() {
    Engine engine;
    engine.Initialize(GetModuleHandle(nullptr), SW_HIDE);
    auto* graphics = engine.GetGraphics();
    auto* assets = engine.GetAssetManager();
    auto* dx = graphics->Renderer().Device().dx;
    std::string error;
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> queue;
    dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&queue));
    if (queue) {
        queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, FALSE);
        queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, FALSE);
        queue->ClearStoredMessages();
    }
    E graph;
    graph.Initialize(graphics);
    graph.SetAssets(assets);
    graph.CreatePreset(E::Preset::Basic);
    graph.SetGraphName("PrecisionMaterial");
    Check(graph.SaveGraph("Resources/Precision.shadergraph.json"), graph.Status());
    std::string guid;
    Check(EditorMaterialAssets::CreateFromGraph(graph, "Resources/Precision.material", guid, error),
          error);
    EditorMaterialAssets editor;
    editor.Initialize(assets, graphics);
    Check(editor.Open(guid, error), error);
    graphics->BeginDraw();
    const auto frame = [&]() {
        graphics->EndDraw();
        graphics->BeginDraw();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({1200, 1000});
        editor.Draw(false, nullptr, [](const auto&) {});
    };
    frame();
    frame();
    auto* window = Child("Material Asset", "MaterialParameters");
    Check(window != nullptr, "Material controls not drawn");
    const auto color = graph.FindNode(2)->propertyId;
    Type(window, InputId(window, color, 0, "R", true), "3.875", frame);
    // Save through the actual material editor shortcut, then read the shared asset back.
    const auto save = [&]() {
        ImGui::FocusWindow(window);
        auto& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddKeyEvent(ImGuiKey_S, true);
        frame();
        io.AddKeyEvent(ImGuiKey_S, false);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        frame();
    };
    save();
    auto source = assets->Materials().Source(guid, error);
    Check(source && source->data.values.parameters.at(color).value.floats[0] == 3.875f,
          "Shared material precision save");
    ImGui::FocusWindow(window);
    auto& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_Z, true);
    frame();
    io.AddKeyEvent(ImGuiKey_Z, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    frame();
    save();
    Check(source->data.values.parameters.empty(),
          "Shared precision input did not Undo to inheritance");
    // Compile the controls into a real material, then confirm their GPU pixels and reset.
    Check(
        VisualScriptAuthoring::WriteText(
            "Resources/PaletteCube.obj",
            "v -0.5 -0.5 -0.5\nv 0.5 -0.5 -0.5\nv 0.5 0.5 -0.5\nv -0.5 0.5 -0.5\nv -0.5 -0.5 0.5\nv 0.5 -0.5 0.5\nv 0.5 0.5 0.5\nv -0.5 0.5 0.5\nf 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\nf 1 2 6\nf 1 6 5\nf 4 8 7\nf 4 7 3\nf 1 5 8\nf 1 8 4\nf 2 3 7\nf 2 7 6\n",
            error),
        error);
    auto model = std::shared_ptr<Model>(graphics->CreateModel("Resources/PaletteCube.obj"));
    Check(model != nullptr, "Palette model");
    Scene scene;
    scene.SetRuntimeUpdateEnabled(false);
    scene.SetAssetManager(assets);
    auto* renderer = scene.CreateGameObject("Palette").AddComponent<ModelRendererComponent>(
        model, graphics->LoadTexture("Resources/white.png"));
    E toon;
    toon.Initialize(graphics);
    toon.SetAssets(assets);
    toon.CreatePreset(E::Preset::Toon);
    toon.SetGraphName("ToonPaletteGPU");
    Check(toon.SaveGraph("Resources/ToonPaletteGPU.shadergraph.json"), toon.Status());
    const auto id = [&](const char* name) {
        for (const auto& n : toon.GetNodes())
            if (n.name == name)
                return n.id;
        throw std::runtime_error(std::string("Missing palette parameter ") + name);
    };
    const auto pixels = [&]() {
        Check(toon.SaveAndCompile(), toon.Status());
        renderer->SetShaderMaterial(0, graphics->CreateMaterial("ToonPaletteGPU"));
        auto image = graphics->RenderMaterialPreview(scene, 0, .4f, .2f, 3, {.1f, .1f, .1f, 1}, 1,
                                                     2, false, "ToonPaletteGPU", "", error, 128);
        Check(image != nullptr, error);
        return ReadPalette(*graphics, image);
    };
    const auto blue = pixels();
    Check(toon.SetPresentedValue(id("ベースの色"), {.9f, .03f, .02f, 1}), "Palette color");
    const auto red = pixels();
    Check(red != blue, "Toon base color did not change GPU pixels");
    const auto redCount = [](const auto& image) {
        size_t count = 0;
        for (size_t i = 0; i < image.size(); i += 4)
            if (image[i] > image[i + 2] + 20)
                ++count;
        return count;
    };
    Check(redCount(red) > redCount(blue) + 20, "Toon red palette is not visible");
    Check(toon.SetPresentedValue(id("影の色"), {.02f, .5f, .02f, 1}), "Shadow color");
    const auto shadow = pixels();
    Check(shadow != red, "Toon shadow color did not affect GPU pixels");
    Check(toon.SetPresentedValue(id("階調数"), {1, 0, 0, 0}), "Toon steps");
    Check(pixels() != shadow, "Toon bands did not affect GPU pixels");
    Check(toon.SetPresentedValue(id("明るさ"), {0, 0, 0, 0}), "Toon brightness");
    Check(pixels() != shadow, "Toon brightness did not affect GPU pixels");
    Check(toon.ResetPresentedValues(), "Palette reset");
    Check(pixels() == blue, "Palette reset did not restore original GPU appearance");
    std::cout
        << "PASS: real GPU Toon base/shadow colors, bands, brightness and reset to original appearance\n";

    // Put a UV-mapped glass pane in front of a high-frequency opaque background.
    Check(
        VisualScriptAuthoring::WriteText(
            "Resources/GlassPane.obj",
            "v -1 -1 0\nv -1 1 0\nv 1 1 0\nv 1 -1 0\nvt 0 1\nvt 0 0\nvt 1 0\nvt 1 1\nf 1/1 2/2 3/3\nf 1/1 3/3 4/4\nf 3/3 2/2 1/1\nf 4/4 3/3 1/1\n",
            error),
        error);
    auto pane = std::shared_ptr<Model>(graphics->CreateModel("Resources/GlassPane.obj"));
    Check(pane != nullptr, "Glass pane model");
    E backdrop;
    backdrop.Initialize(graphics);
    backdrop.SetAssets(assets);
    auto backdropSettings = backdrop.GetSettings();
    backdropSettings.domain = E::Domain::Unlit;
    backdropSettings.blend = E::Blend::Opaque;
    backdrop.SetSettings(backdropSettings);
    const int bgUV = backdrop.AddNode(T::UV), bgCode = backdrop.AddNode(T::CustomHLSL);
    Check(
        backdrop.ConfigureCustomHLSL(
            bgCode, {{"UV", "UV", E::ValueType::Vector2}}, E::ValueType::Vector4,
            "return float4(.1+.8*frac(UV.x*23),.1+.8*frac(UV.y*19),.1+.8*step(.5,frac((UV.x+UV.y)*17)),1);",
            "", error) &&
            backdrop.Connect(bgUV, "Value", bgCode, "UV", error) &&
            backdrop.Connect(bgCode, "Value", 4, "Color", error),
        error);
    backdrop.SetGraphName("GlassBackdropGPU");
    Check(backdrop.SaveGraph("Resources/GlassBackdropGPU.shadergraph.json") &&
              backdrop.SaveAndCompile(),
          backdrop.Status());
    Scene glassScene;
    glassScene.SetRuntimeUpdateEnabled(false);
    glassScene.SetAssetManager(assets);
    auto& bgObject = glassScene.CreateGameObject("Backdrop");
    bgObject.GetTransform().SetPosition({0, 0, 1});
    bgObject.GetTransform().SetScale({4, 4, 1});
    auto* bgRenderer = bgObject.AddComponent<ModelRendererComponent>(
        pane, graphics->LoadTexture("Resources/white.png"));
    bgRenderer->SetShaderMaterial(0, graphics->CreateMaterial("GlassBackdropGPU"));
    auto* glassRenderer = glassScene.CreateGameObject("Glass").AddComponent<ModelRendererComponent>(
        pane, graphics->LoadTexture("Resources/white.png"));
    E glass;
    glass.Initialize(graphics);
    glass.SetAssets(assets);
    glass.CreatePreset(E::Preset::Glass);
    glass.SetGraphName("GlassControlsGPU");
    Check(glass.SaveGraph("Resources/GlassControlsGPU.shadergraph.json"), glass.Status());
    const auto glassId = [&](const char* name) {
        for (const auto& n : glass.GetNodes())
            if (n.name == name)
                return n.id;
        throw std::runtime_error(std::string("Missing glass control ") + name);
    };
    const auto setGlass = [&](const char* name, std::array<float, 4> value) {
        Check(glass.SetPresentedValue(glassId(name), value), std::string("Glass setting ") + name);
    };
    const auto glassPixels = [&]() {
        Check(glass.SaveAndCompile(), glass.Status());
        auto material = graphics->CreateMaterial("GlassControlsGPU");
        Check(material && material->Metadata().sceneRead, "Glass background read not declared");
        glassRenderer->SetShaderMaterial(0, material);
        auto image = graphics->RenderMaterialPreview(glassScene, 0, 0, 0, 3, {.1f, .1f, .1f, 1}, 1,
                                                     2, false, "GlassControlsGPU", "", error, 128);
        Check(image != nullptr, error);
        return ReadPalette(*graphics, image);
    };
    setGlass("屈折のずれ", {0, 0, 0, 0});
    setGlass("UVの歪み", {0, 0, 0, 0});
    setGlass("色収差（ピクセル）", {0, 0, 0, 0});
    setGlass("ガラスの色", {1, 1, 1, 1});
    setGlass("不透明度", {0, 0, 0, 0});
    const auto clearGlass = glassPixels();
    setGlass("不透明度", {1, 0, 0, 0});
    setGlass("ガラスの色", {1, .1f, .1f, 1});
    const auto redGlass = glassPixels();
    Check(redGlass != clearGlass, "Glass color/opaque setting did not affect GPU pixels");
    setGlass("不透明度", {.5f, 0, 0, 0});
    const auto halfGlass = glassPixels();
    Check(halfGlass != redGlass && halfGlass != clearGlass, "Glass half transparency not visible");
    setGlass("不透明度", {0, 0, 0, 0});
    Check(glassPixels() == clearGlass, "Zero opacity does not restore backdrop");
    setGlass("不透明度", {1, 0, 0, 0});
    setGlass("ガラスの色", {1, 1, 1, 1});
    const auto plain = glassPixels();
    setGlass("色収差（ピクセル）", {12, 0, 0, 0});
    const auto chromatic = glassPixels();
    Check(chromatic != plain, "Glass chromatic aberration did not affect GPU pixels");
    setGlass("色収差（ピクセル）", {0, 0, 0, 0});
    setGlass("UVの歪み", {.08f, 0, 0, 0});
    const auto warped = glassPixels();
    Check(warped != plain, "Glass UV warp did not affect GPU pixels");
    setGlass("歪みの細かさ", {12, 0, 0, 0});
    Check(glassPixels() != warped, "Glass warp scale did not affect GPU pixels");
    std::cout
        << "PASS: real GPU glass tint/half transparency/zero opacity, chromatic aberration, UV warp/scale and background dependency\n";

    graphics->EndDraw();
    graphics->FlushGpu();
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
    std::cout
        << "PASS: shared material HDR input, save/Undo to inheritance, GPU preview and no D3D12 errors\n";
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
