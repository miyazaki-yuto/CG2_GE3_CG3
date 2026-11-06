#include "ShaderGraphEditor.h"
#include "ShaderGraphCompiler.h"
#include "ShaderManager.h"
#include "VisualScriptAuthoring.h"
#include "Engine.h"
#include "Graphics.h"
#include "DirectXCommon.h"
#include "Material.h"
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#include <algorithm>
#include <crtdbg.h>
#include <d3d12sdklayers.h>
#include <iostream>
#include <sstream>
using E = ShaderGraphEditor;
using T = E::NodeType;
using V = E::ValueType;
using P = E::PreviewChannel;
void Check(bool v, const std::string& s) {
    if (!v)
        throw std::runtime_error(s);
}
std::string Text(const std::filesystem::path& p) {
    auto s = p.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
void Write(const std::filesystem::path& p, const std::string& text) {
    std::string error;
    Check(VisualScriptAuthoring::WriteText(Text(p), text, error), error);
}
void EasyColorPresets() {
    std::string error;
    E graph;
    graph.Initialize(nullptr);
    const auto before = graph.Serialize();
    graph.CreatePreset(E::Preset::Toon);
    const auto toon = graph.Serialize();
    Check(graph.Undo() && graph.Serialize() == before && graph.Redo() && graph.Serialize() == toon,
          "Toon creation must remain one Undo");
    for (const auto* name :
         {"ベースの色", "影の色", "階調数", "明るさ", "光の方向", "カラー画像"}) {
        auto p = std::find_if(graph.GetNodes().begin(), graph.GetNodes().end(),
                              [&](const auto& n) { return n.name == name; });
        Check(p != graph.GetNodes().end() && graph.ParameterVisible(p->id) &&
                  p->presentation.defaultsCaptured,
              std::string("Missing Toon control: ") + name);
    }
    auto color = std::find_if(graph.GetNodes().begin(), graph.GetNodes().end(),
                              [](const auto& n) { return n.name == "ベースの色"; });
    const int colorId = color->id;
    Check(graph.SetPresentedValue(colorId, {1, .1f, .05f, 1}), "Toon color edit");
    Check(graph.ResetPresentedValues(colorId) && graph.FindNode(colorId)->value[0] == .2f,
          "Toon reset defaults");
    Check(graph.Validate(), graph.Status());
    E legacy;
    legacy.Initialize(nullptr);
    auto settings = legacy.GetSettings();
    settings.domain = E::Domain::Unlit;
    settings.blend = E::Blend::Opaque;
    legacy.SetSettings(settings);
    const int normal = legacy.AddNode(T::Normal), code = legacy.AddNode(T::CustomHLSL);
    const std::string body =
        "float light=saturate(dot(normalize(N),normalize(float3(.3,.8,-.5))));\nfloat band=floor(light*4)/4;\nreturn float4(float3(.2,.5,.9)*(.15+band),1);";
    Check(legacy.ConfigureCustomHLSL(code, {{"N", "法線", V::Vector3, E::Space::World}}, V::Vector4,
                                     body, "", error) &&
              legacy.Connect(normal, "Value", code, "N", error) &&
              legacy.Connect(code, "Value", 4, "Color", error),
          error);
    const auto dir =
        std::filesystem::absolute(".local/Tests/ToonControls-" + std::to_string(GetTickCount64()));
    std::filesystem::create_directories(dir);
    const auto file = dir / "Legacy.shadergraph.json";
    Check(legacy.SaveGraph(file), legacy.Status());
    std::string source;
    Check(VisualScriptAuthoring::ReadText(Text(file), source, error), error);
    E a, b;
    a.Initialize(nullptr);
    b.Initialize(nullptr);
    Check(a.LoadGraph(file) && b.LoadGraph(file) && a.Serialize() == b.Serialize(),
          "Legacy Toon migration IDs must be deterministic");
    Check(a.GetNodes().size() == legacy.GetNodes().size() + 7 && a.Validate(), a.Status());
    std::string unchanged;
    Check(VisualScriptAuthoring::ReadText(Text(file), unchanged, error) && unchanged == source,
          "Reading legacy Toon overwrote source");
    Check(a.SaveGraph(dir / "Upgraded.shadergraph.json") &&
              b.LoadGraph(dir / "Upgraded.shadergraph.json") && a.Serialize() == b.Serialize(),
          "Toon migration/save/load changed parameter IDs");
    auto edited = body;
    edited.replace(edited.find(".2,.5,.9"), std::string(".2,.5,.9").size(), ".9,.2,.1");
    Check(legacy.ConfigureCustomHLSL(code, {{"N", "法線", V::Vector3, E::Space::World}}, V::Vector4,
                                     edited, "", error) &&
              legacy.SaveGraph(dir / "Custom.shadergraph.json") &&
              a.LoadGraph(dir / "Custom.shadergraph.json"),
          error);
    Check(a.GetNodes().size() == legacy.GetNodes().size() && a.FindNode(code)->hlslCode == edited,
          "Custom HLSL was rewritten by migration");
    graph.CreatePreset(E::Preset::Terrain);
    Check(std::any_of(graph.GetNodes().begin(), graph.GetNodes().end(),
                      [](const auto& n) {
                          return n.type == T::Color && n.name == "地形の色" &&
                                 n.presentation.exposed;
                      }),
          "Missing terrain tint");
    Check(graph.Validate(), graph.Status());
    graph.CreatePreset(E::Preset::Rim);
    Check(std::any_of(graph.GetNodes().begin(), graph.GetNodes().end(),
                      [](const auto& n) {
                          return n.name == "リムの色" && n.type == T::Vector3 &&
                                 n.presentation.category == "色";
                      }),
          "Rim RGB parameter lost type or presentation");
    Check(graph.Validate(), graph.Status());
    std::cout
        << "PASS: editable Toon palette/steps/brightness, deterministic non-destructive legacy upgrade, custom code preservation and terrain/rim controls\n";
}

void GlassControls() {
    E glass;
    glass.Initialize(nullptr);
    const auto empty = glass.Serialize();
    glass.CreatePreset(E::Preset::Glass);
    const auto initial = glass.Serialize();
    Check(glass.Undo() && glass.Serialize() == empty && glass.Redo() &&
              glass.Serialize() == initial,
          "Glass preset is not one Undo/Redo");
    Check(glass.GetSettings().domain == E::Domain::Unlit &&
              glass.GetSettings().blend == E::Blend::Transparent && !glass.GetSettings().depthWrite,
          "Glass lighting/blend/depth changed");
    const auto find = [&](const char* name) {
        for (const auto& n : glass.GetNodes())
            if (n.name == name)
                return n.id;
        throw std::runtime_error(std::string("Missing glass control ") + name);
    };
    for (const auto* name :
         {"ガラスの色", "屈折のずれ", "UVの歪み", "歪みの細かさ", "色収差（ピクセル）", "不透明度"})
        Check(glass.ParameterVisible(find(name)), std::string("Hidden glass control ") + name);
    Check(glass.SetPresentedValue(find("ガラスの色"), {.8f, .2f, .1f, .7f}) &&
              glass.SetPresentedValue(find("不透明度"), {.25f, 0, 0, 0}),
          "Glass editing");
    const auto file = std::filesystem::absolute(
        ".local/Tests/Glass-" + std::to_string(GetTickCount64()) + ".shadergraph.json");
    Check(glass.SaveGraph(file), glass.Status());
    E loaded;
    loaded.Initialize(nullptr);
    Check(loaded.LoadGraph(file) && glass.Serialize() == loaded.Serialize() && loaded.Validate(),
          loaded.Status());
    // A stock v5 asset with user-edited tint/offset must retain both values and IDs.
    E old;
    old.Initialize(nullptr);
    old.Select({1, 2, 3});
    old.DeleteSelection();
    auto settings = old.GetSettings();
    settings.domain = E::Domain::Unlit;
    settings.blend = E::Blend::Transparent;
    settings.depthWrite = false;
    old.SetSettings(settings);
    std::string error;
    const int screen = old.AddNode(T::ScreenUV), offset = old.AddNode(T::Vector2),
              warp = old.AddNode(T::Add), sample = old.AddNode(T::SceneColor),
              tint = old.AddNode(T::Color), multiply = old.AddNode(T::Multiply);
    const int output = 4;
    old.RenameNode(output, "表面");
    old.RenameNode(screen, "画面UV");
    old.RenameNode(offset, "屈折のずれ");
    old.RenameNode(warp, "背景をずらす");
    old.RenameNode(sample, "不透明物の背景");
    old.RenameNode(tint, "ガラスの色");
    old.RenameNode(multiply, "背景を着色");
    old.SetValue(offset, {.03f, -.07f, 0, 0});
    old.SetValue(tint, {.4f, .7f, .2f, .8f});
    Check(old.Connect(screen, "Value", warp, "A", error) &&
              old.Connect(offset, "Value", warp, "B", error) &&
              old.Connect(warp, "Value", sample, "A", error) &&
              old.Connect(sample, "Value", multiply, "A", error) &&
              old.Connect(tint, "Value", multiply, "B", error) &&
              old.Connect(multiply, "Value", output, "Color", error),
          error);
    const auto legacyFile = file.parent_path() / (file.stem().string() + "-Legacy.json");
    Check(old.SaveGraph(legacyFile), old.Status());
    std::string source, after;
    Check(VisualScriptAuthoring::ReadText(Text(legacyFile), source, error), error);
    E a, b;
    a.Initialize(nullptr);
    b.Initialize(nullptr);
    Check(a.LoadGraph(legacyFile) && b.LoadGraph(legacyFile) && a.Serialize() == b.Serialize(),
          "Glass upgrade must be deterministic");
    Check(a.GetNodes().size() == 19 && a.FindNode(tint)->value == old.FindNode(tint)->value &&
              a.FindNode(tint)->propertyId == old.FindNode(tint)->propertyId &&
              a.FindNode(offset)->value == old.FindNode(offset)->value &&
              a.GetSettings() == old.GetSettings(),
          "Glass upgrade lost values/IDs or changed lighting/settings");
    Check(VisualScriptAuthoring::ReadText(Text(legacyFile), after, error) && after == source,
          "Glass load overwrote file");
    old.RenameNode(warp, "独自の屈折");
    Check(old.SaveGraph(legacyFile) && b.LoadGraph(legacyFile) && b.GetNodes().size() == 7,
          "Custom glass graph was rewritten");
    std::cout
        << "PASS: glass controls/one Undo/save/load, deterministic legacy upgrade preserving tint/offset/lighting and custom graphs\n";
}

void CPU() {
    const auto dir =
        std::filesystem::absolute(".local/Tests/Experience-" + std::to_string(GetTickCount64()));
    std::filesystem::create_directories(dir);
    std::string error;
    E e;
    e.Initialize(nullptr);
    const auto original = e.Serialize();
    for (auto m : {E::EditMode::Simple, E::EditMode::Nodes, E::EditMode::Advanced})
        e.SetEditMode(m);
    Check(e.Serialize() == original && !e.IsDirty() && !e.Undo(),
          "View modes modified authored data");
    e.CreatePreset(E::Preset::Basic);
    const auto base = e.Serialize();
    Check(e.Undo() && e.Serialize() == original && e.Redo(), "Preset Undo");
    auto ui = e.FindNode(4)->presentation;
    ui.displayName = "表面の粗さ";
    ui.description = "0が滑らか、1がざらざら";
    ui.category = "表面";
    ui.range = true;
    ui.minimum = 0;
    ui.maximum = 1;
    ui.step = .05f;
    ui.control = ShaderParameterPresentation::Control::Slider;
    Check(e.ConfigureParameter(4, ui, error), error);
    Check(e.SetPresentedValue(4, {4, 0, 0, 0}) && e.FindNode(4)->value[0] == 1, "Range");
    const auto changed = e.Serialize();
    Check(e.ResetPresentedValues(4) && e.FindNode(4)->value[0] == .65f && e.Undo() &&
              e.Serialize() == changed,
          "Reset one Undo");
    ui = e.FindNode(4)->presentation;
    ui.conditionId = e.FindNode(3)->propertyId;
    Check(e.ConfigureParameter(4, ui, error) && !e.ParameterVisible(4),
          "Conditional visibility false");
    Check(e.SetPresentedValue(3, {1, 0, 0, 0}) && e.ParameterVisible(4),
          "Conditional visibility true");
    Check(e.RenameNode(3, "UseDetail") && e.ParameterVisible(4),
          "Condition not stable across rename");
    auto cycle = e.FindNode(3)->presentation;
    cycle.conditionId = e.FindNode(4)->propertyId;
    const auto pre = e.Serialize();
    Check(!e.ConfigureParameter(3, cycle, error) && e.Serialize() == pre,
          "Cyclic visibility not atomic");
    e.Select({3, 4});
    e.CopySelection();
    e.Paste();
    const auto& copy = e.GetNodes().back();
    Check(copy.presentation.conditionId == e.GetNodes()[e.GetNodes().size() - 2].propertyId,
          "Copied condition not remapped");
    Check(e.Undo() && e.Serialize() == pre, "Paste Undo");
    e.Select({3});
    e.DeleteSelection();
    Check(e.FindNode(4)->presentation.conditionId.empty(), "Deleted condition not cleared");
    e.Undo();
    const auto file = dir / "Presentation.shadergraph.json";
    Check(e.SaveGraph(file), e.Status());
    E loaded;
    loaded.Initialize(nullptr);
    Check(loaded.LoadGraph(file) && loaded.Serialize() == e.Serialize(), "Metadata roundtrip");
    for (int version : {3, 4}) {
        VisualScriptJson::JsonValue j;
        Check(VisualScriptJson::JsonParser(e.Serialize()).Parse(j, error), error);
        j.object["version"].number = version;
        for (auto& n : j.object["nodes"].array)
            n.object.erase("ui");
        Write(dir / "Old.json", VisualScriptJson::Dump(j, true));
        Check(loaded.LoadGraph(dir / "Old.json") && loaded.Validate(), "Older graph migration");
    }
    ui = e.FindNode(4)->presentation;
    ui.minimum = 2;
    ui.maximum = 1;
    Check(!e.ConfigureParameter(4, ui, error), "Invalid range accepted");
    e.CreatePreset(E::Preset::Basic);
    const int tex = e.AddNode(T::TextureReference), world = e.AddNode(T::Normal);
    auto before = e.Serialize();
    const auto candidates = e.ConnectionCandidates(tex, "Value", "");
    Check(!candidates.empty() && e.Serialize() == before, "Candidate query mutation");
    auto candidate = std::find_if(candidates.begin(), candidates.end(), [](const auto& c) {
        return c.type == T::TextureSample && c.input == "Texture";
    });
    Check(candidate != candidates.end(), "Sampling candidate missing");
    Check(e.AddConnectedNode(*candidate, tex, "Value", 100, 100, error) != 0 && e.Undo() &&
              e.Serialize() == before,
          "Add/connect not one Undo");
    Check(e.SuggestedRepair(tex, "Value", 1, "BaseColor") == E::ConnectionRepair::SampleTexture &&
              e.RepairConnection(tex, "Value", 1, "BaseColor", error),
          error);
    Check(e.Validate() && e.Undo() && e.Serialize() == before, "Texture repair Undo");
    Check(e.SuggestedRepair(world, "Value", 1, "Normal") == E::ConnectionRepair::NormalSpace &&
              e.RepairConnection(world, "Value", 1, "Normal", error),
          error);
    Check(e.Validate() && e.Undo() && e.Serialize() == before, "Space repair Undo");
    int uv = e.AddNode(T::UV);
    before = e.Serialize();
    Check(e.RepairConnection(uv, "Value", 1, "BaseColor", error) && e.Validate() && e.Undo() &&
              e.Serialize() == before,
          "Vector repair Undo");
    E function;
    function.Initialize(nullptr);
    function.ResetFunctionGraph();
    const auto functionFile = dir / "Tint.shadersubgraph.json";
    Check(function.SaveGraph(functionFile), function.Status());
    const int call = e.AddNode(T::Subgraph);
    Check(e.SetSubgraph(call, functionFile, error), error);
    Check(e.SaveGraph(file), e.Status());
    e.SetValue(4, {.3f, 0, 0, 0});
    const auto draft = e.Serialize();
    Check(e.OpenLinkedDocument(functionFile) && e.GetSettings().domain == E::Domain::Function,
          "Open linked graph");
    const int code = e.AddNode(T::CustomHLSL);
    const auto functionDraft = e.Serialize();
    Check(e.BackToDocument() && e.Serialize() == draft && e.IsDirty(), "Draft lost returning");
    Check(e.Undo() && e.FindNode(4)->value[0] != .3f && e.Redo(), "Per-document Undo lost");
    Check(e.OpenLinkedDocument(functionFile) && e.Serialize() == functionDraft && e.Undo() &&
              !e.FindNode(code) && e.Redo(),
          "Subgraph draft/Undo lost");
    Check(e.BackToDocument(), "Return twice");
    auto usages = e.FindSubgraphUsages(functionFile, dir);
    Check(std::any_of(usages.begin(), usages.end(),
                      [&](const auto& u) { return u.nodeId == call && u.unsaved; }),
          "Draft usages missing");
    const auto unchanged = e.Serialize();
    Check(!e.OpenLinkedDocument(dir / "Missing.json") && e.Serialize() == unchanged,
          "Failed navigation destroyed draft");
    ShaderManager shaders;
    std::ostringstream log;
    shaders.Initialize(log);
    int programs = 0;
    for (int preset = 0; preset < 9; ++preset) {
        e.CreatePreset(static_cast<E::Preset>(preset));
        const auto authored = e.Serialize();
        for (int channel = 0; channel <= 6; ++channel) {
            if (channel == 6 ||
                (e.GetSettings().domain == E::Domain::PostProcess && channel >= 2 && channel <= 4))
                continue;
            std::vector<E::Diagnostic> errors;
            auto preview =
                ShaderGraphCompiler::Visualize(e, static_cast<P>(channel), 0, "Value", errors);
            Check(preview && errors.empty(),
                  errors.empty() ? "Visualization" : errors.front().message);
            const bool post = preview->GetSettings().domain == E::Domain::PostProcess;
            const auto stage =
                post ? ShaderGraphCompiler::Stage::Compute : ShaderGraphCompiler::Stage::Pixel;
            const auto source = ShaderGraphCompiler::Generate(*preview, stage, errors);
            Check(!source.empty() && errors.empty(),
                  errors.empty() ? "Empty source" : errors.front().message);
            const auto path = dir / "Preview.hlsl";
            Write(path, source);
            const auto compiled =
                shaders.ReloadShader(path.wstring(), post ? L"cs_6_0" : L"ps_6_0", log);
            Check(compiled != nullptr, "Preview DXC preset=" + std::to_string(preset) +
                                           " channel=" + std::to_string(channel) + "\n" +
                                           log.str() + shaders.GetLastError());
            ++programs;
        }
        Check(e.Serialize() == authored, "Preview changed authored graph");
    }
    e.CreatePreset(E::Preset::Basic);
    for (auto type : {T::Float, T::Vector2, T::Vector3, T::Color, T::Normal, T::TextureReference}) {
        const int id = e.AddNode(type);
        const auto authored = e.Serialize();
        std::vector<E::Diagnostic> errors;
        auto p = ShaderGraphCompiler::Visualize(e, P::Node, id, "Value", errors);
        Check(p != nullptr, "Node visualization");
        auto source = p->GenerateShader(error);
        Write(dir / "Node.hlsl", source);
        Check(!source.empty() &&
                  shaders.ReloadShader((dir / "Node.hlsl").wstring(), L"ps_6_0", log) != nullptr,
              log.str() + shaders.GetLastError() + error);
        Check(e.Serialize() == authored, "Node preview mutation");
    }
    const std::string body =
        "// return comment\nfloat3 n = normalize(Direction); /* float */\nreturn n * 0.5 + 1e-3;";
    auto tokens = ShaderCodeEditor::Tokenize(body, {"Direction"});
    for (auto kind : {ShaderCodeEditor::Kind::Comment, ShaderCodeEditor::Kind::Type,
                      ShaderCodeEditor::Kind::Function, ShaderCodeEditor::Kind::Number,
                      ShaderCodeEditor::Kind::Parameter})
        Check(std::any_of(tokens.begin(), tokens.end(),
                          [&](const auto& t) { return t.kind == kind; }),
              "Lexer kind missing");
    auto words = ShaderCodeEditor::Completions("Dir", {"Direction"}, body);
    Check(std::find(words.begin(), words.end(), "Direction") != words.end(), "Input completion");
    words = ShaderCodeEditor::Completions("norm", {});
    Check(std::find(words.begin(), words.end(), "normalize") != words.end(), "Builtin completion");
    std::cout
        << "PASS: modes, public metadata, conditions/remapping, reset Undo, v3/4 migration, candidate search/repairs, document drafts/Undo/usages, "
        << programs << " preset/channel DXC programs, typed node outputs and lexer/completion\n";
}
void UI() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1280, 800};
    io.DeltaTime = 1.f / 60;
    unsigned char* pixels;
    int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    E e;
    e.Initialize(nullptr);
    e.CreatePreset(E::Preset::Basic);
    e.SetEditMode(E::EditMode::Simple);
    auto frame = [&]() {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({1200, 760});
        e.Draw();
        ImGui::Render();
    };
    frame();
    frame();
    Check(ImGui::FindWindowByName("シェーダーグラフ###Shader Graph") != nullptr, "Main window");
    for (auto mode : {E::EditMode::Simple, E::EditMode::Nodes, E::EditMode::Advanced}) {
        e.SetEditMode(mode);
        frame();
        frame();
    }
    ShaderCodeEditor code;
    std::string text = "float3 c = float3(1,0,0);\nreturn c;";
    int colors = 0;
    bool atLine = false, typedColor = false;
    for (int i = 0; i < 4; ++i) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({700, 400});
        ImGui::Begin("CodeTest");
        if (i == 2)
            code.RequestLine(2);
        code.Draw("##Code", text, {"Color"}, "test", 260);
        ImGui::PushID("test");
        auto* state = ImGui::GetInputTextState(ImGui::GetID("##Code"));
        ImGui::PopID();
        if (i == 3 && state)
            atLine = state->GetCursorPos() == static_cast<int>(text.find("return"));
        ImGui::End();
        ImGui::Render();
    }
    for (auto* window : ImGui::GetCurrentContext()->Windows)
        if (std::string(window->Name).find("CodeTest") != std::string::npos) {
            std::set<ImU32> unique;
            for (const auto& v : window->DrawList->VtxBuffer) {
                unique.insert(v.col);
                typedColor |= v.col == IM_COL32(128, 190, 185, 255);
            }
            colors += (static_cast<int>(unique.size()) >= 5);
        }
    Check(colors > 0 && typedColor, "Syntax colors not drawn");
    Check(atLine, "Requested HLSL line not selected");

    // Completion must edit the active multiline buffer, not only the displayed string.
    std::string completion = "norm";
    auto codeFrame = [&]() {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({700, 400});
        ImGui::Begin("CompletionTest");
        code.Draw("##Edit", completion, {}, "completion", 250);
        ImGui::End();
        ImGui::Render();
    };
    code.RequestLine(1);
    codeFrame();
    codeFrame();
    io.AddKeyEvent(ImGuiKey_End, true);
    codeFrame();
    io.AddKeyEvent(ImGuiKey_End, false);
    codeFrame();
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_Space, true);
    codeFrame();
    io.AddKeyEvent(ImGuiKey_Space, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    codeFrame();
    codeFrame();
    auto* popup = ImGui::GetCurrentContext()->OpenPopupStack.empty()
                      ? nullptr
                      : ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
    Check(popup != nullptr, "Ctrl+Space did not open completion");
    const auto candidate =
        ImVec2(popup->DC.CursorStartPos.x + 20,
               popup->DC.CursorStartPos.y + ImGui::GetTextLineHeightWithSpacing() + 5);
    io.AddMousePosEvent(candidate.x, candidate.y);
    codeFrame();
    io.AddMouseButtonEvent(0, true);
    codeFrame();
    io.AddMouseButtonEvent(0, false);
    codeFrame();
    codeFrame();
    codeFrame();
    Check(completion == "normalize", "Completion did not replace prefix: " + completion);
    // Dropping a resource on empty canvas searches compatible inputs and auto-connects.
    e.SetEditMode(E::EditMode::Nodes);
    e.Select({1, 2, 3, 4});
    e.MoveSelection(-5000, -5000, false);
    const int texture = e.AddNode(T::TextureReference, 20, 20);
    frame();
    frame();
    ImGuiWindow* canvas = nullptr;
    for (auto* window : ImGui::GetCurrentContext()->Windows)
        if (window->Active &&
            std::string(window->Name).find("ShaderGraphCanvas") != std::string::npos)
            canvas = window;
    Check(canvas != nullptr, "Canvas missing");
    ImGui::FocusWindow(canvas);
    const auto origin = canvas->DC.CursorStartPos;
    const auto socket = ImVec2(origin.x + 24 + 20 + 224, origin.y + 24 + 20 + 64);
    const auto before = e.Serialize();
    io.AddMousePosEvent(socket.x, socket.y);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMousePosEvent(origin.x + 550, origin.y + 200);
    frame();
    io.AddMouseButtonEvent(0, false);
    frame();
    frame();
    frame();
    Check(!ImGui::GetCurrentContext()->OpenPopupStack.empty(), "Output drop did not open search");
    io.AddInputCharactersUTF8("TextureSample");
    frame();
    frame();
    io.AddKeyEvent(ImGuiKey_Enter, true);
    frame();
    io.AddKeyEvent(ImGuiKey_Enter, false);
    frame();
    const auto& added = e.GetNodes().back();
    Check(added.type == T::TextureSample && e.InputLink(added, 0).nodeId == texture,
          "Drop search did not add/connect sampling node");
    Check(e.Undo() && e.Serialize() == before, "Drop-add was not one Undo");
    ImGui::DestroyContext();
    std::cout
        << "PASS: three modes, real ImGui highlighting/line navigation/completion and output-drop search/auto-connect/Undo\n";
}
void GPU() {
    Engine engine;
    engine.Initialize(GetModuleHandle(nullptr), SW_HIDE);
    auto* graphics = engine.GetGraphics();
    auto* dx = graphics->Renderer().Device().dx;
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> queue;
    dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&queue));
    if (queue) {
        queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, FALSE);
        queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, FALSE);
        queue->ClearStoredMessages();
    }
    E e;
    e.Initialize(graphics);
    e.CreatePreset(E::Preset::Basic);
    e.SetEditMode(E::EditMode::Simple);
    e.SetGraphName("ExperienceGpu");
    std::string error;
    Check(e.SaveGraph("Resources/Experience.shadergraph.json") && e.SaveAndCompile(), e.Status());
    auto material = graphics->CreateMaterial("ExperienceGpu");
    Check(material && material->GetParameterDefinitions()[0].ui.defaultsCaptured,
          "Runtime UI metadata lost");
    const auto generation = graphics->GetShaderManager()->GetShaderGeneration("ExperienceGpu");
    const auto authored = e.Serialize();
    bool sawLarge = false, sawStandard = false;
    for (auto mode : {E::EditMode::Simple, E::EditMode::Nodes, E::EditMode::Advanced}) {
        e.SetEditMode(mode);
        for (int channel = 0; channel <= 6; ++channel) {
            e.Select({2});
            e.SetPreviewChannel(static_cast<P>(channel), 2);
            for (int f = 0; f < 5; ++f) {
                graphics->BeginDraw();
                ImGui::GetCurrentContext()->Time += .2;
                ImGui::SetNextWindowPos({0, 0});
                ImGui::SetNextWindowSize({1200, 760});
                e.Draw();
                graphics->EndDraw();
            }
        }
        for (const auto& [name, image] : graphics->Renderer().Device().resources.Textures())
            if (name.starts_with("MaterialPreview.")) {
                sawLarge |= mode == E::EditMode::Simple && image->desc.width == 512 &&
                            image->desc.height == 512;
                sawStandard |= mode != E::EditMode::Simple && image->desc.width == 320 &&
                               image->desc.height == 320;
            }
    }
    Check(sawLarge && sawStandard, "Preview resolution did not follow editing mode");
    Check(e.Serialize() == authored &&
              graphics->GetShaderManager()->GetShaderGeneration("ExperienceGpu") == generation,
          "Private preview changed author/installed shader");
    for (const auto& d : e.Diagnostics())
        Check(false, d.message);
    const int code = e.AddNode(T::CustomHLSL);
    Check(e.ConfigureCustomHLSL(code, {}, V::Vector4,
                                "float4 value = float4(1,0,0,1);\nreturn missing_symbol;", "",
                                error),
          error);
    Check(e.Connect(code, "Value", 1, "BaseColor", error), error);
    Check(!e.Compile() && !e.Diagnostics().empty() && e.Diagnostics()[0].nodeId == code &&
              e.Diagnostics()[0].line > 0,
          "HLSL node line diagnostics missing");
    graphics->FlushGpu();
    if (queue)
        for (UINT64 i = 0; i < queue->GetNumStoredMessages(); ++i) {
            SIZE_T size = 0;
            queue->GetMessage(i, nullptr, &size);
            std::vector<uint8_t> storage(size);
            auto* m = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
            queue->GetMessage(i, m, &size);
            Check(m->Severity != D3D12_MESSAGE_SEVERITY_ERROR &&
                      m->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION,
                  m->pDescription);
        }
    std::cout
        << "PASS: large/simple and advanced GPU preview channels, metadata, isolation, HLSL node/line diagnostics and no D3D12 errors\n";
}
int main(int argc, char**) {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    try {
        std::cout.setf(std::ios::unitbuf);
        EasyColorPresets();
        GlassControls();
        CPU();
        if (argc > 1)
            GPU();
        else
            UI();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
