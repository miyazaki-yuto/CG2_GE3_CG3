#include "DebugSelfTests.h"
#ifdef _DEBUG
#include "GameSession.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "PlayModeManager.h"
#include "UIElementComponent.h"
#include "VisualScriptComponent.h"
#include "GameUIRenderer.h"
#include "TextureManager.h"
#include <Windows.h>
#include <dxgi1_6.h>
#include <d3d12.h>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>

struct GameUIRendererTestAccess {
    static bool Font(GameUIRenderer& renderer, const std::vector<std::string>& text, TextureManager& textures, ID3D12GraphicsCommandList* commands) { return renderer.PrepareFont(text,textures,commands); }
    static int Atlas(const GameUIRenderer& renderer) { return renderer.atlas_; }
    static size_t Glyphs(const GameUIRenderer& renderer) { return renderer.glyphs_.size(); }
};
namespace DebugSelfTests {
void RunGameUI() {
    char enabled[2]{};
    if (GetEnvironmentVariableA("CG2_GAME_UI_SELF_TEST",enabled,2) == 0) { return; }
    using N = VisualScriptNodeType;
    std::string error;
    const auto directory = std::filesystem::current_path()/"work"/("CG2_GameUI_"+std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(directory);
    GameSession session; session.SetSaveDirectory(directory);
    SharedGameValue score; score.number = 5; assert(session.Set("Score",score,error));
    SharedGameValue flag; flag.type = SharedGameValue::Type::Boolean; flag.boolean = true; assert(session.Set("Flag",flag,error));
    SharedGameValue position; position.type = SharedGameValue::Type::Vector3; position.vector = {1,2,3}; assert(session.Set("Position",position,error));
    if (!session.Save("Slot1",error)) { std::cerr << error << std::endl; assert(false); } score.number = 8; assert(session.Set("Score",score,error));
    assert(session.Load("Slot1",error)); assert(session.Find("Score")->number == 5 && session.Find("Flag")->boolean && session.Find("Position")->vector.y == 2);
    assert(!session.Set("Score",flag,error)); assert(!session.Save("../outside",error)); assert(!session.Load("Missing",error));
    { std::ofstream out(directory/"Slot1.sav"); out << "CG2GameData 1\n2\n\"Score\" 1 0 99 0 0 0\n\"Broken\" 9 0 0 0 0 0\n"; }
    assert(!session.Load("Slot1",error) && session.Find("Score")->number == 5);
    assert(session.Save("Slot1",error)); // Atomic overwrite of an existing save.
    assert(session.Save("Slot1",error));
    Scene scene("UI Test"); scene.SetRuntimeUpdateEnabled(true);
    auto& button = scene.CreateGameObject("Button"); auto* ui = button.AddComponent<UIElementComponent>(UIElementComponent::Kind::Button);
    ui->position = {20,20,0}; ui->size = {200,60,0};
    auto* script = button.AddComponent<VisualScriptComponent>(); auto& graph = script->GetGraph(); graph.Clear();
    int click = graph.AddNode(N::EventButtonClick).id;
    int move = graph.AddNode(N::Translate).id; graph.FindNode(move)->vectorValue = {1,0,0}; graph.FindNode(move)->boolValue = false;
    assert(graph.Connect(click,0,move,0));
    scene.Update(0.01f);
    const auto mouse = [&](float x,float y,bool press,bool release,bool allowed=true) { scene.ProcessUIInput(x,y,press,release,allowed); };
    mouse(30,30,true,false); mouse(30,30,false,true); scene.Update(0.01f); assert(button.GetTransform().GetLocalPosition().x == 1);
    mouse(30,30,true,false); mouse(500,500,false,true); scene.Update(0.01f); assert(button.GetTransform().GetLocalPosition().x == 1);
    mouse(0,0,true,false); mouse(30,30,false,true); scene.Update(0.01f); assert(button.GetTransform().GetLocalPosition().x == 1);
    ui->interactable = false; mouse(30,30,true,false); mouse(30,30,false,true); scene.Update(0.01f); assert(button.GetTransform().GetLocalPosition().x == 1); ui->interactable = true;
    auto& panel = scene.CreateGameObject("Panel"); auto* panelUI = panel.AddComponent<UIElementComponent>(UIElementComponent::Kind::Panel);
    panelUI->position = {0,0,0}; panelUI->size = {500,500,0}; panelUI->order = 2;
    mouse(30,30,true,false); mouse(30,30,false,true); scene.Update(0.01f); assert(button.GetTransform().GetLocalPosition().x == 1);
    assert(button.SetParent(&panel,false)); panelUI->visible = false; assert(!ui->IsVisible()); panelUI->visible = true;
    panelUI->position = {100,0,0}; assert(ui->GetCanvasPosition().x == 120);
    mouse(130,30,true,false); mouse(130,30,false,true); scene.Update(0.01f); assert(button.GetTransform().GetLocalPosition().x == 2);
    const auto action = [&](N type, const auto& configure) {
        VisualScriptGraph actionGraph; int begin = actionGraph.AddNode(N::EventStart).id; int node = actionGraph.AddNode(type).id;
        configure(*actionGraph.FindNode(node)); assert(actionGraph.Connect(begin,0,node,0));
        VisualScriptRuntime runtime; return runtime.ExecuteEvent(actionGraph,N::EventStart,button,nullptr,0,error);
    };
    assert(action(N::SetUIText,[](auto& n) { n.stringValue="HP: {value}/100"; n.floatValue=42; })); assert(ui->text == "HP: 42/100");
    assert(action(N::SetUIVisible,[](auto& n) { n.boolValue=false; })); assert(!ui->visible); ui->visible = true;
    ui->kind = UIElementComponent::Kind::Gauge;
    assert(action(N::SetUIGauge,[](auto& n) { n.floatValue=150; n.floatValueB=100; })); assert(ui->value == 100 && ui->maximum == 100);
    assert(!action(N::SetUIGauge,[](auto& n) { n.floatValueB=0; })); assert(ui->maximum == 100);
    ui->kind = UIElementComponent::Kind::Button;
    scene.GetGameSession()->SetSaveDirectory(directory);
    assert(action(N::SetSharedFloat,[](auto& n) { n.stringValue="Score"; n.floatValue=42; }));
    assert(action(N::SetSharedBoolean,[](auto& n) { n.boolValue=true; }));
    assert(action(N::SetSharedVector3,[](auto& n) { n.vectorValue={4,5,6}; }));
    assert(scene.GetGameSession()->Find("Score")->number == 42 && scene.GetGameSession()->Find("Flag")->boolean);
    assert(action(N::SaveGame,[](auto&) {})); assert(scene.GetGameSession()->lastError.empty());
    assert(action(N::LoadGame,[](auto&) {}));
    for (N type : {N::GetSharedFloat,N::GetSharedBoolean,N::GetSharedVector3}) {
        VisualScriptGraph read; int begin = read.AddNode(N::EventStart).id; int data = read.AddNode(type).id; int setter = read.AddNode(N::SetPosition).id;
        if (type == N::GetSharedFloat) { int make = read.AddNode(N::MakeVector3).id; assert(read.Connect(data,0,make,0)); assert(read.Connect(make,0,setter,2)); assert(read.Connect(begin,0,setter,0)); }
        if (type == N::GetSharedVector3) { assert(read.Connect(data,0,setter,2)); assert(read.Connect(begin,0,setter,0)); }
        if (type == N::GetSharedBoolean) { int branch = read.AddNode(N::Branch).id; read.FindNode(setter)->vectorValue = {9,0,0}; assert(read.Connect(begin,0,branch,0)); assert(read.Connect(data,0,branch,1)); assert(read.Connect(branch,0,setter,0)); }
        VisualScriptRuntime runtime; assert(runtime.ExecuteEvent(read,N::EventStart,button,nullptr,0,error));
        assert(button.GetTransform().GetLocalPosition().x == (type == N::GetSharedFloat ? 42.0f : type == N::GetSharedBoolean ? 9.0f : 4.0f));
    }
    // Save/load failures take a connected failure branch and retain the live values.
    VisualScriptGraph failed; int begin = failed.AddNode(N::EventStart).id; int load = failed.AddNode(N::LoadGame).id;
    failed.FindNode(load)->stringValue = "Missing"; int marker = failed.AddNode(N::Translate).id; failed.FindNode(marker)->vectorValue = {1,0,0}; failed.FindNode(marker)->boolValue = false;
    assert(failed.Connect(begin,0,load,0)); assert(failed.Connect(load,1,marker,0));
    button.GetTransform().SetLocalPosition({}); VisualScriptRuntime runtime; assert(runtime.ExecuteEvent(failed,N::EventStart,button,nullptr,0,error));
    assert(button.GetTransform().GetLocalPosition().x == 1 && !scene.GetGameSession()->lastError.empty());
    // Serialize all UI fields, then actually transition the Play scene at the safe boundary.
    script->SetScriptPath((directory/"button.vscript").generic_string()); assert(script->SaveGraph());
    SceneSerializer serializer; serializer.Initialize(nullptr,nullptr,nullptr,-1,{});
    std::string json; assert(serializer.SerializeToString(scene,json,error)); Scene restored; assert(serializer.DeserializeFromString(restored,json,error));
    auto* restoredUI = restored.FindGameObject("Button")->GetComponent<UIElementComponent>(); assert(restoredUI && restoredUI->text == ui->text && restoredUI->size.x == 200);
    assert(serializer.Save(scene,(directory/"Level.json").generic_string(),error));
    PlayModeManager mode; mode.Initialize(nullptr,nullptr,nullptr,-1,{});
    assert(mode.StartPlay(scene,error)); auto& play = mode.GetActiveScene(scene); auto shared = play.GetGameSession();
    score.number = 99; assert(shared->Set("Score",score,error));
    assert(shared->RequestScene((directory/"Level.json").generic_string(),error)); assert(mode.ApplyPendingSceneChange(error));
    assert(mode.GetActiveScene(scene).GetGameSession() == shared && shared->Find("Score")->number == 99);
    { std::ofstream out(directory/"Broken.json"); out << "{}"; }
    auto* previous = &mode.GetActiveScene(scene);
    assert(shared->RequestScene((directory/"Broken.json").generic_string(),error)); assert(!mode.ApplyPendingSceneChange(error));
    assert(&mode.GetActiveScene(scene) == previous && !shared->lastError.empty());
    assert(mode.StopPlay(scene,error)); assert(scene.GetGameSession()->Find("Score")->number == 42);
    // Load all node types and their settings through the saved graph format.
    VisualScriptGraph all;
    for (int n = static_cast<int>(N::EventButtonClick); n <= static_cast<int>(N::LoadGame); ++n) { all.AddNode(static_cast<N>(n)); }
    assert(all.Save((directory/"nodes.vscript").generic_string(),error)); VisualScriptGraph loaded;
    assert(loaded.Load((directory/"nodes.vscript").generic_string(),error) && loaded.GetNodes().size() == 13);
    // Native (non-ImGui) GDI font atlas creation and same-handle GPU updates on WARP.
    Microsoft::WRL::ComPtr<IDXGIFactory4> factory; Microsoft::WRL::ComPtr<IDXGIAdapter> warp; Microsoft::WRL::ComPtr<ID3D12Device> device;
    assert(SUCCEEDED(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)))); assert(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp))));
    assert(SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))));
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator; Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> commands;
    assert(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))));
    assert(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&commands))));
    TextureManager textures; textures.Initialize(device.Get()); GameUIRenderer renderer;
    assert(GameUIRendererTestAccess::Font(renderer,{"Score: 123"},textures,commands.Get())); const int atlas = GameUIRendererTestAccess::Atlas(renderer);
    const auto glyphs = GameUIRendererTestAccess::Glyphs(renderer);
    assert(GameUIRendererTestAccess::Font(renderer,{"開始 結果 再挑戦"},textures,commands.Get()));
    assert(GameUIRendererTestAccess::Atlas(renderer) == atlas && GameUIRendererTestAccess::Glyphs(renderer) > glyphs);
    assert(SUCCEEDED(commands->Close()));
    D3D12_COMMAND_QUEUE_DESC queueDesc{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    assert(SUCCEEDED(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue)))); ID3D12CommandList* lists[] = {commands.Get()}; queue->ExecuteCommandLists(1,lists);
    Microsoft::WRL::ComPtr<ID3D12Fence> fence; assert(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))));
    HANDLE done = CreateEvent(nullptr,FALSE,FALSE,nullptr); assert(done != nullptr); assert(SUCCEEDED(queue->Signal(fence.Get(),1)));
    assert(SUCCEEDED(fence->SetEventOnCompletion(1,done))); assert(WaitForSingleObject(done,10000) == WAIT_OBJECT_0); CloseHandle(done);
    textures.ReleaseIntermediateResources(1,1);
    std::error_code ec;
    for (const char* name : {"Slot1.sav","button.vscript","Level.json","Broken.json","nodes.vscript"}) { std::filesystem::remove(directory/name,ec); }
    std::filesystem::remove(directory,ec);
    std::cout << "PASS: native UI click/visibility/text/gauge, shared variables, safe scene transitions, save/load branches, Japanese font atlas GPU updates\n";
}
}
#endif
