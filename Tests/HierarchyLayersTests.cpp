#include "EngineAPI.h"
#include "SceneDocumentManager.h"
#include "EditorUtilityPanels.h"
#include "ShaderGraphEditor.h"
#include "VisualScriptEditor.h"
#include "SceneThumbnailCache.h"
#include "TeamWorkspace.h"
#include "PrefabManager.h"
#include "EditorHistory.h"
#include "AssetManager.h"
#include "Engine.h"
#include "Graphics.h"
#include "DirectXCommon.h"
#include "UIElementComponent.h"
#include "ModelRendererComponent.h"
#include "SpriteRendererComponent.h"
#include "RendererComponent.h"
#include <d3d12sdklayers.h>
#include <crtdbg.h>
#include <iostream>
#include <sstream>
#include <fstream>
#define private public
#include "Editor.h"
#undef private
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
using P = Scene::HierarchyPlacement;
using N = VisualScriptNodeType;
void Check(bool ok, const std::string& message) {
    if (!ok)
        throw std::runtime_error(message);
}
void Write(const std::string& path, const std::string& text) {
    std::string error;
    Check(VisualScriptAuthoring::WriteText(path, text, error), error);
}
std::vector<std::string> Names(const Scene& scene) {
    std::vector<std::string> names;
    for (auto* ui : UILayout::Ordered(scene))
        names.push_back(ui->GetOwner()->GetName());
    return names;
}
class Recorder final : public RendererComponent {
  public:
    Recorder(std::vector<int>& output, int value, int order) : output_(output), value_(value) {
        SetRenderOrder(order);
    }
    void Render() override {
        output_.push_back(value_);
    }

  private:
    std::vector<int>& output_;
    int value_;
};
void CPU() {
    Scene scene;
    scene.SetRuntimeUpdateEnabled(false);
    auto& front = scene.CreateGameObject("Front");
    auto& group = scene.CreateGameObject("Group");
    auto& back = scene.CreateGameObject("Back");
    auto& child = scene.CreateGameObject("ChildFront");
    child.SetParent(&group);
    auto& childBack = scene.CreateGameObject("ChildBack");
    childBack.SetParent(&group);
    for (auto* o : {&front, &group, &back, &child, &childBack})
        o->AddComponent<UIElementComponent>(UIElementComponent::Kind::Panel);
    front.GetComponent<UIElementComponent>()->order = -100;
    back.GetComponent<UIElementComponent>()->order = 100;
    Check(Names(scene) ==
              std::vector<std::string>{"Back", "Group", "ChildBack", "ChildFront", "Front"},
          "Sibling stacking/parent background");
    std::string error;
    Check(scene.MoveInHierarchy(back, &front, P::Before, error), error);
    Check(Names(scene).back() == "Back", "Top row was not drawn last");
    Check(scene.MoveInHierarchy(back, &front, P::After, error), error);
    Check(front.GetSiblingIndex() == 0 && back.GetSiblingIndex() == 1,
          "Same-parent before/after move");
    child.GetTransform().GetLocalTransform().translate = {3, 4, 0};
    group.GetTransform().GetLocalTransform().translate = {9, 2, 0};
    const auto world = child.GetTransform().GetWorldPosition();
    Check(scene.MoveInHierarchy(child, &front, P::LastChild, error) &&
              std::abs(child.GetTransform().GetWorldPosition().x - world.x) < .001f,
          "Reparent changed world position");
    Check(scene.MoveInHierarchy(child, &group, P::LastChild, error), error);
    SceneSerializer serializer;
    serializer.Initialize(nullptr, nullptr, nullptr, -1, {});
    std::string before, after;
    Check(serializer.SerializeToString(scene, before, error), error);
    Check(!scene.MoveInHierarchy(group, &child, P::LastChild, error) &&
              serializer.SerializeToString(scene, after, error) && after == before,
          "Cycle rejection modified the scene");
    scene.SetHierarchyDrawOrder(false);
    Check(Names(scene).back() == "Back", "Legacy numeric order unavailable");
    Check(serializer.SerializeToString(scene, before, error), error);
    Scene restored;
    Check(serializer.DeserializeFromString(restored, before, error, false) &&
              !restored.UsesHierarchyDrawOrder() && Names(restored) == Names(scene),
          error);
    scene.SetHierarchyDrawOrder(true);
    child.SetSiblingIndex(0);
    back.SetSiblingIndex(0);
    Check(serializer.SerializeToString(scene, before, error), error);
    Check(serializer.DeserializeFromString(restored, before, error, false) &&
              restored.UsesHierarchyDrawOrder() && Names(restored) == Names(scene),
          "Reordered hierarchy did not survive serialization");
    const auto unchanged = Names(restored);
    auto bad = before;
    const auto key = bad.find("\"hierarchyDrawOrder\": true");
    Check(key != std::string::npos, "Missing order setting");
    bad.replace(key, std::string("\"hierarchyDrawOrder\": true").size(),
                "\"hierarchyDrawOrder\": 1");
    Check(!serializer.DeserializeFromString(restored, bad, error, false) &&
              Names(restored) == unchanged,
          "Invalid ordering setting was not atomic");
    Scene renderScene;
    std::vector<int> hits;
    auto& a = renderScene.CreateGameObject("A");
    auto& b = renderScene.CreateGameObject("B");
    a.AddComponent<Recorder>(hits, 1, 500);
    b.AddComponent<Recorder>(hits, 2, 100);
    renderScene.Render();
    Check(hits == std::vector<int>{2, 1}, "Hierarchy was not primary within the transparent stage");
    renderScene.SetHierarchyDrawOrder(false);
    hits.clear();
    renderScene.Render();
    Check(hits == std::vector<int>{2, 1}, "Legacy renderer sorting changed");
    a.SetSiblingIndex(1);
    renderScene.SetHierarchyDrawOrder(true);
    hits.clear();
    renderScene.Render();
    Check(hits == std::vector<int>{1, 2}, "Renderer sibling swap ignored");
    Scene historyScene;
    const auto h1 = historyScene.CreateGameObject("First").GetId(),
               h2 = historyScene.CreateGameObject("Second").GetId();
    EditorHistory history;
    history.Initialize(&serializer);
    std::string snapshot;
    Check(history.Capture(historyScene, snapshot, error), error);
    historyScene.FindGameObject(h2)->SetSiblingIndex(0);
    Check(history.Commit(historyScene, "Reorder", snapshot, h2, h2, error), error);
    uint64_t selected = h2;
    Check(history.Undo(historyScene, selected, error) &&
              historyScene.FindGameObject(h1)->GetSiblingIndex() == 0 && selected == h2,
          "Hierarchy Undo/selection");
    Check(history.Redo(historyScene, selected, error) &&
              historyScene.FindGameObject(h2)->GetSiblingIndex() == 0,
          "Hierarchy Redo");
    // The visually front button must receive the click event, using the same order.
    Scene clicks;
    auto& top = clicks.CreateGameObject("Top");
    auto& bottom = clicks.CreateGameObject("Bottom");
    std::vector<VisualScriptComponent*> scripts;
    for (auto* object : {&top, &bottom}) {
        auto* ui = object->AddComponent<UIElementComponent>(UIElementComponent::Kind::Button);
        ui->position = {0, 0, 0};
        ui->size = {200, 200, 0};
        auto* script = object->AddComponent<VisualScriptComponent>(nullptr, "");
        auto& graph = script->GetGraph();
        graph.Clear();
        graph.AddVariable(VisualScriptValueType::Float).name = "Clicked";
        const int event = graph.AddNode(N::EventButtonClick).id;
        graph.FindNode(event)->stringValue = "Click";
        auto& set = graph.AddNode(N::SetFloatVariable);
        set.stringValue = "Clicked";
        set.floatValue = 1;
        Check(graph.Connect(event, 0, set.id, 0, &error), error);
        scripts.push_back(script);
    }
    clicks.SetRuntimeUpdateEnabled(true);
    clicks.Update(0);
    clicks.ProcessUIInput(50, 50, true, false, true);
    clicks.ProcessUIInput(50, 50, false, true, true);
    clicks.Update(0);
    Check(scripts[0]->GetRuntimeVariables().at("Clicked").number == 1 &&
              scripts[1]->GetRuntimeVariables().at("Clicked").number == 0,
          "UI hit order disagrees with paint order");
    clicks.SetRuntimeUpdateEnabled(false);
    Check(clicks.MoveInHierarchy(bottom, &top, P::Before, error), error);
    clicks.SetRuntimeUpdateEnabled(true);
    for (auto* script : scripts)
        script->Start();
    clicks.ProcessUIInput(50, 50, true, false, true);
    clicks.ProcessUIInput(50, 50, false, true, true);
    clicks.Update(0);
    Check(scripts[1]->GetRuntimeVariables().at("Clicked").number == 1 &&
              scripts[0]->GetRuntimeVariables().at("Clicked").number == 0,
          "Reordered UI click did not follow the front element");
    std::cout
        << "PASS: hierarchy/group ordering, move/cycle/world preservation, legacy mode, atomic save/load, renderer order, snapshot Undo/Redo and UI click routing\n";
}
std::vector<uint8_t> ReadTexture(Graphics& graphics,
                                 const std::shared_ptr<Rendering::RenderTexture>& texture) {
    auto* dx = graphics.Renderer().Device().dx;
    auto* commands = dx->GetCommandList();
    const auto desc = texture->native->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes = 0;
    dx->GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    auto readback = graphics.Renderer().Device().resources.Buffer(
        bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_HEAP_TYPE_READBACK);
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {texture->native.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE};
    commands->ResourceBarrier(1, &b);
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = texture->native.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.pResource = readback.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = footprint;
    commands->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    commands->ResourceBarrier(1, &b);
    graphics.EndDraw();
    graphics.FlushGpu();
    graphics.BeginDraw();
    void* data = nullptr;
    Check(SUCCEEDED(readback->Map(0, nullptr, &data)), "Preview readback");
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
    auto* g = engine.GetGraphics();
    auto* assets = engine.GetAssetManager();
    auto* dx = g->Renderer().Device().dx;
    std::string error;
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> queue;
    dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&queue));
    if (queue) {
        queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, FALSE);
        queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, FALSE);
        queue->ClearStoredMessages();
    }
    g->BeginDraw();
    g->SetUIAssets(assets);
    g->SetSsaoEnabled(false);
    g->SetBloomEnabled(false);
    g->SetAntiAliasingMode(AntiAliasingMode::None);
    const auto pixels = [&](Scene& scene) {
        auto texture = g->RenderMaterialPreview(scene, 0, 0, 0, 3, {.02f, .02f, .02f, 1}, 1, 2,
                                                false, "HierarchyTests", "", error, 256);
        Check(texture != nullptr, error);
        return ReadTexture(*g, texture);
    };
    const auto center = [](const auto& p, int channel) {
        return p[(128 * 256 + 128) * 4 + channel];
    };
    Scene uiScene;
    auto& red = uiScene.CreateGameObject("Red");
    auto& blue = uiScene.CreateGameObject("Blue");
    for (auto* o : {&red, &blue}) {
        auto* ui = o->AddComponent<UIElementComponent>(UIElementComponent::Kind::Panel);
        ui->position = {0, 0, 0};
        ui->size = {1280, 720, 0};
        ui->color = o == &red ? Vector4{1, 0, 0, 1} : Vector4{0, 0, 1, 1};
    }
    const auto redUi = pixels(uiScene);
    Check(center(redUi, 0) > 200 && center(redUi, 2) < 30,
          "Top hierarchy UI was not visually front");
    Check(uiScene.MoveInHierarchy(blue, &red, P::Before, error), error);
    const auto blueUi = pixels(uiScene);
    Check(center(blueUi, 2) > 200 && center(blueUi, 0) < 30,
          "UI hierarchy reorder did not change pixels");
    Scene sprites;
    const int white = g->LoadTexture("Resources/white.png");
    auto& sr = sprites.CreateGameObject("Red");
    auto& sb = sprites.CreateGameObject("Blue");
    for (auto* o : {&sr, &sb}) {
        o->GetTransform().GetLocalTransform().scale = {400, 400, 1};
        auto* sprite = o->AddComponent<SpriteRendererComponent>(g->GetSprite(), white);
        sprite->SetColor(o == &sr ? Vector4{1, 0, 0, 1} : Vector4{0, 0, 1, 1});
    }
    const auto spriteRed = pixels(sprites);
    Check(sprites.MoveInHierarchy(sb, &sr, P::Before, error), error);
    const auto spriteBlue = pixels(sprites);
    Check(spriteRed != spriteBlue && center(spriteRed, 0) > center(spriteRed, 2) &&
              center(spriteBlue, 2) > center(spriteBlue, 0),
          "Sprite hierarchy reorder did not control overlap");
    Write(
        "Resources/Cube.obj",
        "v -0.5 -0.5 -0.5\nv 0.5 -0.5 -0.5\nv 0.5 0.5 -0.5\nv -0.5 0.5 -0.5\nv -0.5 -0.5 0.5\nv 0.5 -0.5 0.5\nv 0.5 0.5 0.5\nv -0.5 0.5 0.5\nf 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\nf 1 2 6\nf 1 6 5\nf 4 8 7\nf 4 7 3\nf 1 5 8\nf 1 8 4\nf 2 3 7\nf 2 7 6\n");
    auto model =
        assets->LoadModel(assets->ImportModel("Resources/Cube.obj", &error), false, &error);
    Check(model != nullptr, error);
    Scene models;
    auto& mr = models.CreateGameObject("Red");
    auto& mb = models.CreateGameObject("Blue");
    for (auto* o : {&mr, &mb}) {
        o->GetTransform().GetLocalTransform().translate.z = o == &mr ? -.2f : .2f;
        auto* renderer = o->AddComponent<ModelRendererComponent>(model, white);
        renderer->SetLightingEnabled(false);
        renderer->SetColor(o == &mr ? Vector4{1, 0, 0, .5f} : Vector4{0, 0, 1, .5f});
        Check(renderer->GetRenderOrder() == RendererComponent::kTransparentRenderOrder,
              "Transparent model was not in transparent stage");
    }
    const auto transparentRed = pixels(models);
    Check(models.MoveInHierarchy(mb, &mr, P::Before, error), error);
    const auto transparentBlue = pixels(models);
    Check(transparentRed != transparentBlue &&
              center(transparentRed, 0) > center(transparentRed, 2) &&
              center(transparentBlue, 2) > center(transparentBlue, 0),
          "Transparent models did not follow hierarchy (depth writes)");
    for (auto* o : {&mr, &mb}) {
        auto c = o->GetComponent<ModelRendererComponent>()->GetColor();
        c.w = 1;
        o->GetComponent<ModelRendererComponent>()->SetColor(c);
    }
    const auto opaqueBefore = pixels(models);
    Check(models.MoveInHierarchy(mr, &mb, P::Before, error), error);
    const auto opaqueAfter = pixels(models);
    Check(opaqueBefore == opaqueAfter, "Hierarchy reorder broke opaque 3D depth occlusion");
    auto& io = ImGui::GetIO();
    Scene edit;
    edit.SetAssetManager(assets);
    auto& first = edit.CreateGameObject("First");
    auto& second = edit.CreateGameObject("Second");
    const auto firstId = first.GetId(), secondId = second.GetId();
    PrefabManager prefabs;
    prefabs.Initialize(assets, g, engine.GetInputManager());
    Editor editor;
    editor.Initialize(assets, &prefabs, g, engine.GetInputManager(), white, {}, {});
    editor.selectedGameObjectId_ = secondId;
    const auto frame = [&]() {
        g->EndDraw();
        g->BeginDraw();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({620, 900});
        std::string playMessage;
        EditorContext context{edit, false, playMessage};
        editor.Draw(context);
    };
    frame();
    frame();
    frame();
    ImGui::FocusWindow(ImGui::FindWindowByName("ヒエラルキー###Hierarchy"));
    io.AddKeyEvent(ImGuiMod_Alt, true);
    io.AddKeyEvent(ImGuiKey_UpArrow, true);
    frame();
    io.AddKeyEvent(ImGuiKey_UpArrow, false);
    io.AddKeyEvent(ImGuiMod_Alt, false);
    frame();
    Check(edit.FindGameObject(secondId)->GetSiblingIndex() == 0,
          "Alt+Up did not reorder hierarchy");
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_Z, true);
    frame();
    io.AddKeyEvent(ImGuiKey_Z, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    frame();
    Check(edit.FindGameObject(firstId)->GetSiblingIndex() == 0 &&
              editor.GetSelectedGameObjectId() == secondId,
          "Hierarchy reorder undo/selection");
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_Y, true);
    frame();
    io.AddKeyEvent(ImGuiKey_Y, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    frame();
    Check(edit.FindGameObject(secondId)->GetSiblingIndex() == 0, "Hierarchy reorder redo");
    // Drag the selected top row below its sibling; preview must not mutate the scene.
    auto* hierarchy = ImGui::FindWindowByName("ヒエラルキー###Hierarchy");
    ImGui::FocusWindow(hierarchy);
    const auto headerColor = ImGui::GetColorU32(ImGuiCol_Header);
    ImVec2 rowMin(1e9f, 1e9f), rowMax(-1e9f, -1e9f);
    bool found = false;
    for (const auto& vertex : hierarchy->DrawList->VtxBuffer)
        if (vertex.col == headerColor) {
            rowMin.x = (std::min)(rowMin.x, vertex.pos.x);
            rowMin.y = (std::min)(rowMin.y, vertex.pos.y);
            rowMax.x = (std::max)(rowMax.x, vertex.pos.x);
            rowMax.y = (std::max)(rowMax.y, vertex.pos.y);
            found = true;
        }
    Check(found && rowMax.y > rowMin.y, "Could not locate selected hierarchy row");
    const float rowHeight = rowMax.y - rowMin.y;
    const ImVec2 sourcePoint(rowMin.x + 70, (rowMin.y + rowMax.y) * .5f),
        targetPoint(sourcePoint.x, rowMax.y + ImGui::GetStyle().ItemSpacing.y + rowHeight * .85f);
    io.AddMousePosEvent(sourcePoint.x, sourcePoint.y);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMousePosEvent(sourcePoint.x + 20, sourcePoint.y);
    frame();
    io.AddMousePosEvent(targetPoint.x, targetPoint.y);
    frame();
    Check(edit.FindGameObject(secondId)->GetSiblingIndex() == 0,
          "Drag preview mutated sibling order");
    io.AddMouseButtonEvent(0, false);
    frame();
    frame();
    Check(edit.FindGameObject(secondId)->GetSiblingIndex() == 1 &&
              edit.FindGameObject(secondId)->GetParent() == nullptr,
          "Bottom-edge drop did not reorder siblings");

    g->EndDraw();
    g->FlushGpu();
    if (queue)
        for (UINT64 i = 0; i < queue->GetNumStoredMessages(); ++i) {
            SIZE_T bytes = 0;
            queue->GetMessage(i, nullptr, &bytes);
            std::vector<uint8_t> storage(bytes);
            auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
            queue->GetMessage(i, message, &bytes);
            Check(message->Severity != D3D12_MESSAGE_SEVERITY_ERROR &&
                      message->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION,
                  message->pDescription);
        }
    std::cout
        << "PASS: real GPU UI/sprite/transparent overlap changes, opaque depth preserved and no D3D12 errors\n";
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
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
