#include "DebugSelfTests.h"

#ifdef _DEBUG

#include "AssetManager.h"
#include "AudioManager.h"
#include "ModelRendererComponent.h"
#include "SpriteRendererComponent.h"
#include "PrimitiveRendererComponent.h"
#include "ParticleEmitterComponent.h"
#include "Material.h"
#include "ShaderManager.h"
#include <functional>
#include <sstream>
#include <iostream>
#include <dxgi1_6.h>
#include "ColliderComponent.h"
#include "GameObject.h"
#include "InputManager.h"
#include <limits>
#include "LightingManager.h"
#include "Model.h"
#include "PlayModeManager.h"
#include "PrefabInstanceComponent.h"
#include "PrefabManager.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "RigidbodyComponent.h"
#include "VisualScriptComponent.h"
#include "VisualScriptEdit.h"

#include <Windows.h>

#include <cassert>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>

// Narrow access for deterministic input snapshots without DirectInput hardware.
struct InputManagerTestAccess {
    static void Frame(InputManager& input, int key, WORD buttons, SHORT x, SHORT y, bool mouse = false, bool connected = true) {
        input.previousKeyboard_ = input.currentKeyboard_;
        input.previousGamepad_ = input.currentGamepad_;
        input.previousMouse_ = input.currentMouse_;
        input.currentKeyboard_.fill(0);
        if (key != 0) {
            const int scan = InputManager::VirtualKeyToDirectInputKey(key);
            assert(scan >= 0 && scan < 256);
            input.currentKeyboard_[static_cast<size_t>(scan)] = 0x80;
        }
        input.currentGamepad_ = {};
        input.currentGamepad_.Gamepad.wButtons = buttons;
        input.currentGamepad_.Gamepad.sThumbLX = x;
        input.currentGamepad_.Gamepad.sThumbLY = y;
        input.currentGamepad_.Gamepad.bRightTrigger = connected ? 255 : 0;
        input.isGamepadConnected_ = connected;
        input.currentMouse_ = {};
        input.currentMouse_.rgbButtons[0] = mouse ? 0x80 : 0;
        input.currentMouse_.lX = 5; input.currentMouse_.lY = -3; input.currentMouse_.lZ = 120;
        input.currentMousePosition_ = {123,45};
        input.UpdateActions();
    }
};

struct VisualScriptRuntimeTestAccess {
    static int Sound(const VisualScriptRuntime& runtime, const std::string& path) { return runtime.audioInstances_.at(path); }
};

namespace DebugSelfTests {

void RunPresentationNodes() {
    char enabled[2]{};
    if (GetEnvironmentVariableA("CG2_PRESENTATION_SELF_TEST",enabled,2) == 0) { return; }
    using N = VisualScriptNodeType;
    std::string error;
    const auto connect = [](VisualScriptGraph& graph,int a,int out,int b,int in) { assert(graph.Connect(a,out,b,in)); };
    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
    const auto modelPath = root/"externals/assimp/test/models/glTF2/simple_skin/simple_skin.gltf";
    auto model = std::make_shared<Model>();
    std::vector<TextureVertexData> vertices; std::vector<uint32_t> indices; std::string texture;
    assert(model->LoadModelFile(modelPath.generic_string(),vertices,indices,texture));
    assert(model->GetAnimationCount() > 0 && model->GetMaterialCount() > 0);
    const auto clip = model->GetAnimation(0)->name;
    const float duration = model->GetAnimation(0)->durationSeconds;
    assert(duration > 0);
    Scene scene("Presentation Test"); scene.SetRuntimeUpdateEnabled(true);
    auto& object = scene.CreateGameObject("Actor");
    auto* renderer = object.AddComponent<ModelRendererComponent>(model,-1);
    auto* sprite = object.AddComponent<SpriteRendererComponent>(nullptr,-1);
    auto* primitive = object.AddComponent<PrimitiveRendererComponent>(nullptr,PrimitiveRendererComponent::PrimitiveType::Sphere,-1);
    auto* emitter = object.AddComponent<ParticleEmitterComponent>(nullptr,-1);
    emitter->SetPlayOnAwake(false); emitter->SetEmissionRate(0); emitter->SetBurstCount(3);
    auto* script = object.AddComponent<VisualScriptComponent>(); script->GetGraph().Clear();
    auto& events = script->GetGraph();
    int finished = events.AddNode(N::EventAnimationFinished).id; events.FindNode(finished)->stringValue = clip;
    int translate = events.AddNode(N::Translate).id;
    events.FindNode(translate)->vectorValue = {1,0,0}; events.FindNode(translate)->boolValue = false;
    connect(events,finished,0,translate,0);
    renderer->SetAnimationLooping(false); assert(renderer->PlayAnimation(clip,true));
    scene.Update(duration);
    assert(object.GetTransform().GetLocalPosition().x == 1 && !renderer->IsAnimationPlaying());
    scene.Update(duration); assert(object.GetTransform().GetLocalPosition().x == 1);
    assert(renderer->PlayAnimation(clip,false)); scene.Update(duration);
    assert(object.GetTransform().GetLocalPosition().x == 1); // No repeated completion from a held Play node.
    renderer->SetAnimationLooping(true); assert(renderer->PlayAnimation(clip,true));
    scene.Update(duration*3); assert(object.GetTransform().GetLocalPosition().x == 1);
    renderer->SetAnimationLooping(false); assert(renderer->PlayAnimation(clip,true));
    renderer->PauseAnimation(); scene.Update(duration); assert(object.GetTransform().GetLocalPosition().x == 1);
    renderer->StopAnimation(); scene.Update(duration); assert(object.GetTransform().GetLocalPosition().x == 1);
    assert(renderer->PlayAnimation(clip,true)); renderer->SetAnimationPlaybackSpeed(0);
    scene.Update(duration); assert(object.GetTransform().GetLocalPosition().x == 1);
    renderer->SetAnimationPlaybackSpeed(1); scene.Update(duration);
    assert(object.GetTransform().GetLocalPosition().x == 2);
    // The completion handler can switch playback without mutating an active update stack.
    events.DisconnectInput(translate,0);
    int idle = events.AddNode(N::PlayAnimation).id; events.FindNode(idle)->stringValue = clip;
    events.FindNode(idle)->boolValue = true; events.FindNode(idle)->key = 1;
    connect(events,finished,0,idle,0); renderer->SetAnimationLooping(false); assert(renderer->PlayAnimation(clip,true));
    scene.Update(duration); assert(renderer->IsAnimationPlaying() && renderer->IsAnimationLooping());
    renderer->StopAnimation();

    const auto action = [&](N type, const std::function<void(VisualScriptNode&)>& configure) {
        VisualScriptGraph graph;
        int begin=graph.AddNode(N::EventStart).id; int node=graph.AddNode(type).id;
        configure(*graph.FindNode(node)); connect(graph,begin,0,node,0);
        VisualScriptRuntime runtime;
        return runtime.ExecuteEvent(graph,N::EventStart,object,nullptr,0,error);
    };
    assert(action(N::PlayAnimation,[&](auto& n) { n.stringValue=clip; n.boolValue=false; }));
    assert(renderer->IsAnimationPlaying());
    assert(action(N::StopAnimation,[](auto&) {})); assert(!renderer->IsAnimationPlaying());
    assert(!action(N::PlayAnimation,[](auto& n) { n.stringValue="Missing Clip"; }));
    assert(action(N::PlayParticles,[](auto&) {}));
    assert(emitter->IsPlaying() && emitter->GetAliveParticleCount()==3);
    assert(action(N::StopParticles,[](auto& n) { n.boolValue=false; }));
    assert(!emitter->IsPlaying() && emitter->GetAliveParticleCount()==3);
    assert(action(N::StopParticles,[](auto& n) { n.boolValue=true; }));
    assert(emitter->GetAliveParticleCount()==0);
    assert(action(N::SetRendererColor,[](auto& n) { n.vectorValue={0.2f,0.4f,0.6f}; n.floatValue=0.5f; }));
    assert(renderer->GetColor().x==0.2f && sprite->GetColor().y==0.4f && primitive->GetColor().w==0.5f);
    assert(!action(N::SetRendererColor,[](auto& n) { n.floatValue=-1; }));

    // Compile a minimal material on WARP to validate successful shader/parameter changes.
    Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
    Microsoft::WRL::ComPtr<IDXGIAdapter> warp;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    assert(SUCCEEDED(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory))));
    assert(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp))));
    assert(SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))));
    D3D12_ROOT_PARAMETER parameter{}; parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; parameter.Descriptor.ShaderRegister=3;
    D3D12_ROOT_SIGNATURE_DESC rootDesc{}; rootDesc.NumParameters=1; rootDesc.pParameters=&parameter;
    rootDesc.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    Microsoft::WRL::ComPtr<ID3DBlob> signature, diagnostics;
    assert(SUCCEEDED(D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&signature,&diagnostics)));
    Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature;
    assert(SUCCEEDED(device->CreateRootSignature(0,signature->GetBufferPointer(),signature->GetBufferSize(),IID_PPV_ARGS(&rootSignature))));
    D3D12_INPUT_ELEMENT_DESC input{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline{}; pipeline.InputLayout={&input,1};
    pipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    pipeline.RasterizerState.DepthClipEnable=TRUE; pipeline.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pipeline.SampleMask=UINT_MAX; pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pipeline.NumRenderTargets=1; pipeline.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;
    pipeline.SampleDesc.Count=1;
    const auto directory=std::filesystem::temp_directory_path()/("CG2_Presentation_"+std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(directory);
    { std::ofstream out(directory/"test.vs.hlsl"); out << "float4 main(float3 position:POSITION):SV_Position{return float4(position,1);}"; }
    { std::ofstream out(directory/"test.ps.hlsl"); out << "cbuffer Params:register(b3){float Brightness;};float4 main():SV_Target{return float4(Brightness,0,0,1);}"; }
    { std::ofstream out(directory/"test.shader.json"); out << R"({"name":"PresentationTest","vertexShader":"test.vs.hlsl","pixelShader":"test.ps.hlsl","cull":"None","depthTest":false,"depthWrite":false,"parameters":[{"name":"Brightness","type":"float","offset":0,"default":1}]})"; }
    std::ostringstream log;
    ShaderManager shaders; shaders.Initialize(log); shaders.SetMaterialPipelineTemplate(device.Get(),rootSignature.Get(),pipeline);
    assert(shaders.LoadShaderDefinition(directory/"test.shader.json",log));
    scene.SetMediaServices(nullptr,&shaders);
    assert(action(N::SetShaderMaterial,[](auto& n) { n.stringValue="PresentationTest"; n.inputCode=0; }));
    const auto shared = renderer->GetShaderMaterial(0); assert(shared && shared->GetShaderName()=="PresentationTest");
    auto& other=scene.CreateGameObject("Other"); auto* otherRenderer=other.AddComponent<ModelRendererComponent>(model,-1);
    otherRenderer->SetShaderMaterial(0,shared);
    assert(action(N::SetMaterialFloat,[](auto& n) { n.stringValue="Brightness"; n.floatValue=0.25f; }));
    assert(renderer->GetShaderMaterial(0)->GetParameter("Brightness")->floats[0]==0.25f);
    assert(otherRenderer->GetShaderMaterial(0)->GetParameter("Brightness")->floats[0]==1);
    assert(!action(N::SetMaterialFloat,[](auto& n) { n.stringValue="Missing"; }));
    assert(!action(N::SetShaderMaterial,[](auto& n) { n.stringValue="Missing"; }));
    assert(action(N::SetShaderMaterial,[](auto& n) { n.stringValue.clear(); }));
    assert(renderer->GetShaderMaterial(0)==nullptr);

    // A silent WAV exercises actual independent XAudio2 voices without audible output.
    const auto wave=directory/"silent.wav";
    { std::ofstream out(wave,std::ios::binary); const auto u32=[&](uint32_t v) { out.write(reinterpret_cast<const char*>(&v),4); }; const auto u16=[&](uint16_t v) { out.write(reinterpret_cast<const char*>(&v),2); };
      out.write("RIFF",4); u32(36+16000); out.write("WAVEfmt ",8); u32(16); u16(1); u16(1); u32(8000); u32(16000); u16(2); u16(16); out.write("data",4); u32(16000); std::string silence(16000,'\0'); out.write(silence.data(),16000); }
    AudioManager audio;
    if (audio.Initialize()) {
        const int source=audio.LoadWave(wave.generic_string()); assert(source>=0);
        const int a=audio.CreateInstance(source), b=audio.CreateInstance(source); assert(a>=0 && b>=0 && a!=b);
        assert(audio.Play(a,true) && audio.Play(b,true)); audio.Stop(a);
        assert(!audio.IsPlaying(a) && audio.IsPlaying(b)); audio.ReleaseInstance(a); audio.ReleaseInstance(b);
        scene.SetMediaServices(&audio,&shaders);
        VisualScriptGraph sound;
        int begin=sound.AddNode(N::EventStart).id; int play=sound.AddNode(N::PlayAudio).id;
        sound.FindNode(play)->stringValue=wave.generic_string(); sound.FindNode(play)->boolValue=true;
        connect(sound,begin,0,play,0);
        VisualScriptRuntime first,second;
        assert(first.ExecuteEvent(sound,N::EventStart,object,nullptr,0,error));
        assert(second.ExecuteEvent(sound,N::EventStart,other,nullptr,0,error));
        const int firstHandle=VisualScriptRuntimeTestAccess::Sound(first,wave.generic_string());
        const int secondHandle=VisualScriptRuntimeTestAccess::Sound(second,wave.generic_string());
        assert(firstHandle!=secondHandle && audio.IsPlaying(firstHandle) && audio.IsPlaying(secondHandle));
        sound.DisconnectInput(play,0);
        int volume=sound.AddNode(N::SetSoundVolume).id; sound.FindNode(volume)->stringValue=wave.generic_string(); sound.FindNode(volume)->floatValue=0.2f;
        connect(sound,begin,0,volume,0); assert(first.ExecuteEvent(sound,N::EventStart,object,nullptr,0,error));
        sound.DisconnectInput(volume,0);
        int stop=sound.AddNode(N::StopSound).id; sound.FindNode(stop)->stringValue=wave.generic_string();
        connect(sound,begin,0,stop,0); assert(first.ExecuteEvent(sound,N::EventStart,object,nullptr,0,error));
        assert(!audio.IsPlaying(firstHandle) && audio.IsPlaying(secondHandle));
        first.ResetVariables(sound); assert(!audio.IsPlaying(firstHandle)); second.StopAudio(); assert(!audio.IsPlaying(secondHandle));
        std::cout << "PASS: independent silent XAudio2 voices and Script play/stop/volume/cleanup\n";
    } else { std::cout << "SKIP: XAudio2 device unavailable; audio playback not verified\n"; }
    scene.SetMediaServices(nullptr,nullptr);
    // Missing service and invalid target paths remain diagnosable.
    assert(!action(N::PlayAudio,[&](auto& n) { n.stringValue=wave.generic_string(); }));
    VisualScriptGraph all;
    for (int n=static_cast<int>(N::PlayAudio);n<=static_cast<int>(N::SetMaterialFloat);++n) { all.AddNode(static_cast<N>(n)); }
    assert(all.Save((directory/"nodes.vscript").generic_string(),error));
    VisualScriptGraph loaded; assert(loaded.Load((directory/"nodes.vscript").generic_string(),error)); assert(loaded.GetNodes().size()==11);
    for (size_t i=0;i<all.GetNodes().size();++i) { assert(loaded.GetNodes()[i].type==all.GetNodes()[i].type && loaded.GetNodes()[i].key==all.GetNodes()[i].key && loaded.GetNodes()[i].boolValue==all.GetNodes()[i].boolValue); }
    std::error_code ec;
    for (const char* name : {"test.vs.hlsl","test.ps.hlsl","test.shader.json","silent.wav","nodes.vscript"}) { std::filesystem::remove(directory/name,ec); }
    std::filesystem::remove(directory,ec);
    std::cout << "PASS: animation finish/loop/pause/stop/restart, particle lifecycle, colors, WARP material switching and per-object parameters, graph roundtrip\n";
}



void RunInputPhysicsNodes() {
    using N = VisualScriptNodeType;
    using S = InputManager::ActionSource;
    InputManager input;
    std::string error;
    InputManagerTestAccess::Frame(input,VK_SPACE,0,0,0);
    assert(input.IsActionPressed("Jump") && input.IsActionTriggered("Jump"));
    InputManagerTestAccess::Frame(input,0,XINPUT_GAMEPAD_A,0,0);
    assert(input.IsActionPressed("Jump") && !input.IsActionTriggered("Jump"));
    InputManagerTestAccess::Frame(input,0,0,0,0);
    assert(input.IsActionReleased("Jump"));
    InputManagerTestAccess::Frame(input,'D',0,32767,0);
    assert(input.GetActionValue("MoveX") == 1.0f);
    InputManagerTestAccess::Frame(input,0,0,-32768,0);
    assert(input.GetLeftStick().x == -1.0f && input.GetActionValue("MoveX") == -1.0f);
    InputManagerTestAccess::Frame(input,0,0,100,100);
    assert(input.GetLeftStick().x == 0.0f);
    auto bindings = input.GetActionBindings();
    bindings["Jump"] = {{S::Key,'J',1},{S::GamepadButton,XINPUT_GAMEPAD_B,1}};
    assert(input.SetActionBindings(bindings,error));
    InputManagerTestAccess::Frame(input,'J',0,0,0);
    assert(input.IsActionTriggered("Jump"));
    const auto config = std::filesystem::temp_directory_path()/"CG2_InputActionsSelfTest.cfg";
    assert(input.SaveActionBindings(config.generic_string(),error));
    InputManager restoredInput;
    assert(restoredInput.LoadActionBindings(config.generic_string(),error));
    assert(restoredInput.GetActionBindings().at("Jump")[0].code == 'J');
    bindings["Jump"][0].scale = std::numeric_limits<float>::infinity();
    assert(!input.SetActionBindings(bindings,error));
    assert(input.GetActionBindings().at("Jump")[0].code == 'J');
    { std::ofstream out(config); out << "CG2InputActions 1\n1\n\"Broken\" 1\n0 999 1\n"; }
    assert(!restoredInput.LoadActionBindings(config.generic_string(),error));
    assert(restoredInput.HasAction("Jump"));
    std::error_code ec; std::filesystem::remove(config,ec);

    Scene scene("Input Physics Nodes");
    auto& owner = scene.CreateGameObject("Owner");
    owner.SetTag("Player"); owner.SetLayer(31);
    auto* body = owner.AddComponent<RigidbodyComponent>(); body->SetUseGravity(false);
    const auto connect = [](VisualScriptGraph& graph,int a,int out,int b,int in) { assert(graph.Connect(a,out,b,in)); };
    const auto evaluate = [&](N type, bool vector, bool boolean) {
        VisualScriptGraph graph;
        int begin = graph.AddNode(N::EventStart).id;
        int data = graph.AddNode(type).id;
        if (type == N::ActionValue || type == N::ActionPressed || type == N::ActionTriggered || type == N::ActionReleased) { graph.FindNode(data)->stringValue = "Jump"; }
        if (type == N::CompareTag) { graph.FindNode(data)->stringValue = "Player"; }
        int set = graph.AddNode(N::SetPosition).id;
        if (boolean) {
            int branch = graph.AddNode(N::Branch).id;
            graph.FindNode(set)->vectorValue = {1,0,0};
            connect(graph,begin,0,branch,0); connect(graph,data,0,branch,1); connect(graph,branch,0,set,0);
        } else {
            connect(graph,begin,0,set,0);
            if (vector) { connect(graph,data,0,set,2); }
            else { int make = graph.AddNode(N::MakeVector3).id; connect(graph,data,0,make,0); connect(graph,make,0,set,2); }
        }
        owner.GetTransform().SetLocalPosition({});
        VisualScriptRuntime runtime;
        assert(runtime.ExecuteEvent(graph,N::EventStart,owner,&input,0,error));
        return owner.GetTransform().GetLocalPosition();
    };
    InputManagerTestAccess::Frame(input,0,0,0,0,false);
    InputManagerTestAccess::Frame(input,'J',XINPUT_GAMEPAD_A,32767,32767,true);
    assert(evaluate(N::ActionValue,false,false).x == 1);
    assert(evaluate(N::ActionPressed,false,true).x == 1);
    assert(evaluate(N::ActionTriggered,false,true).x == 1);
    const auto move = evaluate(N::MoveAction,true,false);
    assert(std::abs(move.Length()-1) < 0.0001f && move.x > 0 && move.z > 0);
    assert(evaluate(N::MousePressed,false,true).x == 1);
    assert(evaluate(N::MouseTriggered,false,true).x == 1);
    assert(evaluate(N::MousePosition,true,false).x == 123);
    assert(evaluate(N::MouseDelta,true,false).y == -3);
    assert(evaluate(N::MouseWheel,false,false).x == 1);
    assert(evaluate(N::GamepadConnected,false,true).x == 1);
    assert(evaluate(N::GamepadPressed,false,true).x == 1);
    assert(evaluate(N::GamepadTriggered,false,true).x == 1);
    assert(evaluate(N::GamepadLeftStick,true,false).x == 1);
    assert(evaluate(N::GamepadRightStick,true,false).x == 0);
    assert(evaluate(N::GamepadLeftTrigger,false,false).x == 0);
    assert(evaluate(N::GamepadRightTrigger,false,false).x == 1);
    InputManagerTestAccess::Frame(input,0,0,0,0,false);
    assert(evaluate(N::ActionReleased,false,true).x == 1);
    assert(evaluate(N::MouseReleased,false,true).x == 1);
    assert(evaluate(N::GamepadReleased,false,true).x == 1);
    InputManagerTestAccess::Frame(input,0,0,0,0,false,false);
    assert(evaluate(N::GamepadConnected,false,true).x == 0);
    assert(evaluate(N::CompareTag,false,true).x == 1);
    assert(evaluate(N::LayerMatches,false,true).x == 1);
    assert(evaluate(N::GetLayer,false,false).x == 31);
    body->SetVelocity({2,3,4});
    assert(evaluate(N::GetVelocity,true,false).y == 3);
    for (N type : {N::SetVelocity,N::AddForce}) {
        VisualScriptGraph graph;
        int begin=graph.AddNode(N::EventStart).id; int action=graph.AddNode(type).id;
        graph.FindNode(action)->vectorValue={4,0,0}; connect(graph,begin,0,action,0);
        body->SetVelocity({}); body->SetMass(2);
        VisualScriptRuntime runtime;
        assert(runtime.ExecuteEvent(graph,N::EventStart,owner,&input,0,error));
        if (type == N::SetVelocity) { assert(body->GetVelocity().x == 4); }
        else { body->Update(0.5f); assert(body->GetVelocity().x == 1); }
    }

    Scene world("Raycast Test");
    auto& sphere=world.CreateGameObject("Sphere"); sphere.SetTag("Enemy"); sphere.SetLayer(31);
    sphere.GetTransform().SetLocalPosition({0,0,5});
    auto* collider=sphere.AddComponent<ColliderComponent>(nullptr,-1,ColliderComponent::ColliderType::Sphere); collider->SetRadius(1);
    auto& box=world.CreateGameObject("Box"); box.SetLayer(2); box.GetTransform().SetLocalPosition({0,0,8});
    auto* boxCollider=box.AddComponent<ColliderComponent>(nullptr,-1,ColliderComponent::ColliderType::Aabb); boxCollider->SetHalfExtents({1,1,1});
    Scene::RaycastHit hit;
    assert(world.Raycast({},{0,0,2},100,hit) && hit.object == &sphere && std::abs(hit.distance-4) < 0.0001f && hit.normal.z < -0.99f);
    assert(!world.Raycast({},{0,0,1},3,hit));
    assert(world.Raycast({},{0,0,1},100,hit,1u << 2) && hit.object == &box && std::abs(hit.distance-7) < 0.0001f);
    assert(world.Raycast({},{0,0,1},100,hit,0xFFFFFFFFu,false,sphere.GetId()) && hit.object == &box);
    assert(world.Raycast({0,0,5},{0,0,1},0,hit) && hit.distance == 0);
    assert(!world.Raycast({},{},100,hit) && hit.object == nullptr);
    assert(!world.Raycast({},{1,0,0},100,hit));
    collider->SetTrigger(true);
    assert(world.Raycast({},{0,0,1},100,hit) && hit.object == &box);
    assert(world.Raycast({},{0,0,1},100,hit,0xFFFFFFFFu,true) && hit.object == &sphere);
    collider->SetEnabled(false);
    boxCollider->SetColliderType(ColliderComponent::ColliderType::Obb);
    box.GetTransform().SetLocalRotation({0,0.78539816f,0});
    assert(world.Raycast({},{0,0,1},100,hit) && hit.object == &box && std::abs(hit.distance-(8-std::sqrt(2.0f))) < 0.001f);
    box.SetActive(false); assert(!world.Raycast({},{0,0,1},100,hit)); box.SetActive(true);
    world.DestroyGameObject(box); assert(!world.Raycast({},{0,0,1},100,hit));
    // Raycast node output types can drive branches, references, and transforms.
    collider->SetEnabled(true); collider->SetTrigger(false);
    auto& rayOwner=world.CreateGameObject("RayOwner");
    for (int output=0;output<5;++output) {
        VisualScriptGraph graph; int begin=graph.AddNode(N::EventStart).id; int ray=graph.AddNode(N::Raycast).id;
        graph.FindNode(ray)->vectorValueB={0,0,1}; graph.FindNode(ray)->layerMask=0x80000000u;
        int setter=graph.AddNode(N::SetPosition).id;
        if (output==0) {
            int branch=graph.AddNode(N::Branch).id; graph.FindNode(setter)->vectorValue={1,0,0};
            connect(graph,begin,0,branch,0); connect(graph,ray,0,branch,1); connect(graph,branch,0,setter,0);
        } else {
            connect(graph,begin,0,setter,0);
            if (output==1) { connect(graph,ray,1,setter,1); graph.FindNode(setter)->vectorValue={0,0,5}; }
            else if (output==4) { int make=graph.AddNode(N::MakeVector3).id; connect(graph,ray,4,make,0); connect(graph,make,0,setter,2); }
            else { connect(graph,ray,output,setter,2); }
        }
        rayOwner.GetTransform().SetLocalPosition({});
        VisualScriptRuntime runtime;
        assert(runtime.ExecuteEvent(graph,N::EventStart,rayOwner,&input,0,error));
        const auto position=rayOwner.GetTransform().GetLocalPosition();
        if (output==0) { assert(position.x==1); }
        if (output==2) { assert(std::abs(position.z-4)<0.0001f); }
        if (output==3) { assert(position.z < -0.99f); }
        if (output==4) { assert(std::abs(position.x-4)<0.0001f); }
    }
    // The shared scene serializer also covers prefab/Play/Undo metadata persistence.
    SceneSerializer serializer; serializer.Initialize(nullptr,nullptr,nullptr,-1,{});
    std::string json;
    assert(serializer.SerializeToString(scene,json,error));
    Scene loaded;
    assert(serializer.DeserializeFromString(loaded,json,error));
    assert(loaded.FindGameObject("Owner")->GetTag()=="Player" && loaded.FindGameObject("Owner")->GetLayer()==31);
    VisualScriptGraph graph;
    for (int n=static_cast<int>(N::ActionValue);n<=static_cast<int>(N::GetLayer);++n) { graph.AddNode(static_cast<N>(n)); }
    const auto path=std::filesystem::temp_directory_path()/"CG2_InputPhysicsNodesSelfTest.vscript";
    assert(graph.Save(path.generic_string(),error));
    VisualScriptGraph roundtrip; assert(roundtrip.Load(path.generic_string(),error));
    assert(roundtrip.GetNodes().size()==26);
    for (size_t i=0;i<graph.GetNodes().size();++i) {
        assert(roundtrip.GetNodes()[i].inputCode==graph.GetNodes()[i].inputCode);
        assert(roundtrip.GetNodes()[i].layerMask==graph.GetNodes()[i].layerMask);
    }
    // Existing formatVersion 2 assets omit the new fields and must still load.
    std::ifstream source(path); std::string legacy((std::istreambuf_iterator<char>(source)),{}); source.close();
    // Replace the whole number: the current version has two digits, so changing one character gives 23.
    const auto currentVersion=std::to_string(VisualScriptGraph::kFormatVersion);
    const auto version=legacy.find("\"formatVersion\": "+currentVersion); assert(version!=std::string::npos); legacy.replace(version+17,currentVersion.size(),"2");
    { std::ofstream out(path); out << legacy; }
    assert(roundtrip.Load(path.generic_string(),error));
    std::filesystem::remove(path,ec);
    OutputDebugStringA("Input / Rigidbody / Raycast / classification nodes self-test succeeded.\n");
}



namespace {

class CollisionProbe final : public Component {
public:
    void OnCollisionEnter(ColliderComponent& /*other*/) override {
        ++enterCount;
    }
    void OnCollisionStay(ColliderComponent& /*other*/) override {
        ++stayCount;
    }
    void OnCollisionExit(ColliderComponent& /*other*/) override {
        ++exitCount;
    }

    int enterCount = 0;
    int stayCount = 0;
    int exitCount = 0;
};

} // namespace

void RunPhysics() {
    // 接地、めり込み解消、Enter/Stay/Exitを同じScene更新で確認する。
    Scene scene("Physics Self Test");
    scene.SetRuntimeUpdateEnabled(true);

    GameObject& floor = scene.CreateGameObject("Floor");
    ColliderComponent* floorCollider =
        floor.AddComponent<ColliderComponent>(
            nullptr, -1, ColliderComponent::ColliderType::Aabb);
    floorCollider->SetHalfExtents({ 5.0f, 0.5f, 5.0f });
    RigidbodyComponent* floorBody =
        floor.AddComponent<RigidbodyComponent>();
    floorBody->SetBodyType(RigidbodyComponent::BodyType::Static);

    GameObject& ball = scene.CreateGameObject("Ball");
    ball.GetTransform().SetWorldPosition({ 0.0f, 0.75f, 0.0f });
    ColliderComponent* ballCollider =
        ball.AddComponent<ColliderComponent>(
            nullptr, -1, ColliderComponent::ColliderType::Sphere);
    ballCollider->SetRadius(0.5f);
    RigidbodyComponent* ballBody =
        ball.AddComponent<RigidbodyComponent>();
    ballBody->SetUseGravity(false);
    ballBody->SetVelocity({ 0.0f, -1.0f, 0.0f });
    CollisionProbe* probe = ball.AddComponent<CollisionProbe>();

    scene.Update(1.0f / 60.0f);
    assert(probe->enterCount == 1);
    assert(ballBody->IsGrounded());
    assert(ball.GetTransform().GetWorldPosition().y > 0.99f);
    assert(std::abs(ballBody->GetVelocity().y) < 0.0001f);

    scene.Update(1.0f / 60.0f);
    assert(probe->stayCount == 1);
    ball.GetTransform().SetWorldPosition({ 0.0f, 3.0f, 0.0f });
    scene.Update(1.0f / 60.0f);
    assert(probe->exitCount == 1);

    // Triggerは通知だけで、位置と速度を補正しない。
    Scene triggerScene("Trigger Self Test");
    triggerScene.SetRuntimeUpdateEnabled(true);
    GameObject& trigger = triggerScene.CreateGameObject("Trigger");
    ColliderComponent* triggerCollider =
        trigger.AddComponent<ColliderComponent>(
            nullptr, -1, ColliderComponent::ColliderType::Aabb);
    triggerCollider->SetHalfExtents({ 5.0f, 0.5f, 5.0f });
    triggerCollider->SetTrigger(true);
    GameObject& triggerBall = triggerScene.CreateGameObject("Trigger Ball");
    triggerBall.GetTransform().SetWorldPosition({ 0.0f, 0.75f, 0.0f });
    triggerBall.AddComponent<ColliderComponent>(
        nullptr, -1, ColliderComponent::ColliderType::Sphere);
    RigidbodyComponent* triggerBody =
        triggerBall.AddComponent<RigidbodyComponent>();
    triggerBody->SetUseGravity(false);
    triggerBody->SetVelocity({ 0.0f, -1.0f, 0.0f });
    CollisionProbe* triggerProbe =
        triggerBall.AddComponent<CollisionProbe>();
    triggerScene.Update(1.0f / 60.0f);
    assert(triggerProbe->enterCount == 1);
    assert(std::abs(
        triggerBall.GetTransform().GetWorldPosition().y -
        (0.75f - 1.0f / 60.0f)) < 0.0001f);
    assert(std::abs(triggerBody->GetVelocity().y + 1.0f) < 0.0001f);

    // 両方の反発係数が1なら、床へ向かう速度が上向きへ反転する。
    Scene bounceScene("Bounce Self Test");
    bounceScene.SetRuntimeUpdateEnabled(true);
    GameObject& bounceFloor = bounceScene.CreateGameObject("Bounce Floor");
    ColliderComponent* bounceFloorCollider =
        bounceFloor.AddComponent<ColliderComponent>(
            nullptr, -1, ColliderComponent::ColliderType::Aabb);
    bounceFloorCollider->SetHalfExtents({ 5.0f, 0.5f, 5.0f });
    RigidbodyComponent* bounceFloorBody =
        bounceFloor.AddComponent<RigidbodyComponent>();
    bounceFloorBody->SetBodyType(RigidbodyComponent::BodyType::Static);
    bounceFloorBody->SetRestitution(1.0f);
    GameObject& bounceBall = bounceScene.CreateGameObject("Bounce Ball");
    bounceBall.GetTransform().SetWorldPosition({ 0.0f, 0.75f, 0.0f });
    bounceBall.AddComponent<ColliderComponent>(
        nullptr, -1, ColliderComponent::ColliderType::Sphere);
    RigidbodyComponent* bounceBody =
        bounceBall.AddComponent<RigidbodyComponent>();
    bounceBody->SetUseGravity(false);
    bounceBody->SetRestitution(1.0f);
    bounceBody->SetVelocity({ 0.0f, -2.0f, 0.0f });
    bounceScene.Update(1.0f / 60.0f);
    assert(bounceBody->GetVelocity().y > 1.99f);

    // Kinematicは重力や力を受けず、指定速度だけで移動する。
    Scene kinematicScene("Kinematic Self Test");
    kinematicScene.SetRuntimeUpdateEnabled(true);
    GameObject& platform = kinematicScene.CreateGameObject("Platform");
    RigidbodyComponent* kinematicBody =
        platform.AddComponent<RigidbodyComponent>();
    kinematicBody->SetBodyType(RigidbodyComponent::BodyType::Kinematic);
    kinematicBody->SetVelocity({ 2.0f, 0.0f, 0.0f });
    kinematicScene.Update(0.5f);
    assert(std::abs(
        platform.GetTransform().GetWorldPosition().x - 1.0f) < 0.0001f);

    // AABBと回転OBBのSAT判定も確認する。
    Scene obbScene("OBB Self Test");
    GameObject& aabbObject = obbScene.CreateGameObject("AABB");
    ColliderComponent* aabb = aabbObject.AddComponent<ColliderComponent>(
        nullptr, -1, ColliderComponent::ColliderType::Aabb);
    aabb->SetHalfExtents({ 1.0f, 1.0f, 1.0f });
    GameObject& obbObject = obbScene.CreateGameObject("OBB");
    obbObject.GetTransform().SetWorldPosition({ 1.5f, 0.0f, 0.0f });
    obbObject.GetTransform().SetLocalRotation({ 0.0f, 0.78539816f, 0.0f });
    ColliderComponent* obb = obbObject.AddComponent<ColliderComponent>(
        nullptr, -1, ColliderComponent::ColliderType::Obb);
    obb->SetHalfExtents({ 1.0f, 1.0f, 1.0f });
    ColliderComponent::Contact obbContact{};
    assert(ColliderComponent::ComputeContact(*aabb, *obb, obbContact));
    assert(obbContact.penetration > 0.0f);
    obbObject.GetTransform().SetWorldPosition({ 10.0f, 0.0f, 0.0f });
    assert(!ColliderComponent::ComputeContact(*aabb, *obb, obbContact));

    // 離れたCollider群ではSweep and PruneがN^2の狭域判定を発生させない。
    Scene broadPhaseScene("Broad Phase Self Test");
    broadPhaseScene.SetRuntimeUpdateEnabled(true);
    constexpr size_t kColliderCount = 64;
    for (size_t index = 0; index < kColliderCount; ++index) {
        GameObject& object = broadPhaseScene.CreateGameObject("Separated");
        object.GetTransform().SetWorldPosition({
            static_cast<float>(index) * 10.0f, 0.0f, 0.0f
        });
        object.AddComponent<ColliderComponent>(
            nullptr, -1, ColliderComponent::ColliderType::Sphere);
    }
    broadPhaseScene.Update(1.0f / 60.0f);
    assert(broadPhaseScene.GetLastColliderCount() == kColliderCount);
    assert(broadPhaseScene.GetLastNarrowPhaseTestCount() == 0);

    // RigidbodyとColliderの設定がメモリ上のScene保存・復元を往復できる。
    SceneSerializer serializer;
    serializer.Initialize(nullptr, nullptr, nullptr, -1, {});
    std::string serializedScene;
    std::string serializerMessage;
    assert(serializer.SerializeToString(
        scene, serializedScene, serializerMessage));
    assert(serializedScene.find("\"type\": \"Rigidbody\"") !=
        std::string::npos);
    Scene restoredScene("Restored Physics Self Test");
    assert(serializer.DeserializeFromString(
        restoredScene, serializedScene, serializerMessage));
    const GameObject* restoredBall = restoredScene.FindGameObject("Ball");
    assert(restoredBall != nullptr);
    assert(restoredBall->GetComponent<ColliderComponent>() != nullptr);
    const RigidbodyComponent* restoredBody =
        restoredBall->GetComponent<RigidbodyComponent>();
    assert(restoredBody != nullptr);
    assert(restoredBody->GetMass() == ballBody->GetMass());
    assert(restoredBody->UsesGravity() == ballBody->UsesGravity());

    OutputDebugStringA("Physics self-test succeeded.\n");
}

// Regression checks for editor-authored gameplay rules; no GPU is required.
void RunVisualScriptRules() {
    using N = VisualScriptNodeType;
    Scene scene("Rules Test");
    auto& owner = scene.CreateGameObject("Owner");
    VisualScriptRuntime runtime;
    std::string error;
    const auto approximatelyEqual = [](float a, float b) { return std::abs(a - b) < 0.0001f; };
    const auto connect = [](VisualScriptGraph& graph, int a, int out, int b, int in) { assert(graph.Connect(a, out, b, in)); };
    const auto execute = [&](VisualScriptGraph& graph, N event = N::EventStart, const std::string& name = "") {
        return runtime.ExecuteEvent(graph, event, owner, nullptr, 0.0f, error, nullptr, name);
    };
    // Feed numeric outputs through MakeVector3 into an observable transform.
    for (N type : {N::SubtractFloat, N::DivideFloat, N::ClampFloat, N::RandomFloat, N::RandomInteger}) {
        VisualScriptGraph graph;
        int event = graph.AddNode(N::EventStart).id;
        int data = graph.AddNode(type).id;
        graph.FindNode(data)->floatValue = 9.0f;
        graph.FindNode(data)->floatValueB = type == N::ClampFloat ? 1.0f : 3.0f;
        graph.FindNode(data)->vectorValue.x = 4.0f;
        if (type == N::RandomFloat || type == N::RandomInteger) {
            graph.FindNode(data)->floatValue = -2.0f;
            graph.FindNode(data)->floatValueB = 3.0f;
        }
        int vector = graph.AddNode(N::MakeVector3).id;
        int setter = graph.AddNode(N::SetPosition).id;
        connect(graph, event, 0, setter, 0); connect(graph, data, 0, vector, 0); connect(graph, vector, 0, setter, 2);
        for (int sample = 0; sample < 32; ++sample) {
            assert(execute(graph));
            const float value = owner.GetTransform().GetLocalPosition().x;
            if (type == N::SubtractFloat) { assert(approximatelyEqual(value, 6)); }
            if (type == N::DivideFloat) { assert(approximatelyEqual(value, 3)); }
            if (type == N::ClampFloat) { assert(approximatelyEqual(value, 4)); }
            if (type == N::RandomFloat || type == N::RandomInteger) { assert(value >= -2 && value <= 3); }
            if (type == N::RandomInteger) { assert(value == std::floor(value)); }
        }
        if (type == N::DivideFloat) { graph.FindNode(data)->floatValueB = 0; assert(!execute(graph) && !error.empty()); }
        if (type == N::ClampFloat) { graph.FindNode(data)->floatValueB = 10; assert(!execute(graph)); }
        if (type == N::RandomFloat || type == N::RandomInteger) { graph.FindNode(data)->floatValueB = -3; assert(!execute(graph)); }
    }
    for (N type : {N::AddVector3, N::SubtractVector3, N::ScaleVector3, N::NormalizeVector3, N::VectorDistance}) {
        VisualScriptGraph graph;
        int event = graph.AddNode(N::EventStart).id;
        int data = graph.AddNode(type).id;
        graph.FindNode(data)->vectorValue = {3,4,0};
        graph.FindNode(data)->floatValue = 2;
        int setter = graph.AddNode(N::SetPosition).id;
        connect(graph, event, 0, setter, 0);
        if (type == N::VectorDistance) {
            int vector = graph.AddNode(N::MakeVector3).id;
            connect(graph, data, 0, vector, 0); connect(graph, vector, 0, setter, 2);
        } else { connect(graph, data, 0, setter, 2); }
        if (type == N::AddVector3 || type == N::SubtractVector3) {
            int b = graph.AddNode(N::Vector3Value).id; graph.FindNode(b)->vectorValue = {1,2,0}; connect(graph, b, 0, data, 1);
        }
        assert(execute(graph));
        const auto value = owner.GetTransform().GetLocalPosition();
        if (type == N::AddVector3) { assert(approximatelyEqual(value.x,4) && approximatelyEqual(value.y,6)); }
        if (type == N::SubtractVector3) { assert(approximatelyEqual(value.x,2) && approximatelyEqual(value.y,2)); }
        if (type == N::ScaleVector3) { assert(approximatelyEqual(value.x,6) && approximatelyEqual(value.y,8)); }
        if (type == N::NormalizeVector3) {
            assert(approximatelyEqual(value.x,0.6f) && approximatelyEqual(value.y,0.8f));
            graph.FindNode(data)->vectorValue = {}; assert(execute(graph));
            assert(approximatelyEqual(owner.GetTransform().GetLocalPosition().x,0));
        }
        if (type == N::VectorDistance) { assert(approximatelyEqual(value.x,5)); }
    }
    for (N type : {N::DoOnce, N::Cooldown, N::Delay, N::StartTimer}) {
        VisualScriptGraph graph;
        owner.GetTransform().SetLocalPosition({}); runtime.ResetVariables(graph);
        int event = graph.AddNode(N::EventStart).id;
        int gate = graph.AddNode(type).id;
        graph.FindNode(gate)->floatValue = 0.5f;
        int move = graph.AddNode(N::Translate).id; graph.FindNode(move)->vectorValue = {1,0,0}; graph.FindNode(move)->boolValue = false;
        connect(graph,event,0,gate,0); connect(graph,gate,type == N::StartTimer ? 1 : 0,move,0);
        assert(execute(graph)); assert(execute(graph));
        if (type == N::Delay || type == N::StartTimer) {
            assert(approximatelyEqual(owner.GetTransform().GetLocalPosition().x,0));
            assert(runtime.Tick(graph,owner,nullptr,0.25f,error));
            assert(approximatelyEqual(owner.GetTransform().GetLocalPosition().x,0));
            assert(runtime.Tick(graph,owner,nullptr,0.25f,error));
            assert(approximatelyEqual(owner.GetTransform().GetLocalPosition().x,1));
            assert(runtime.Tick(graph,owner,nullptr,0.5f,error));
            assert(approximatelyEqual(owner.GetTransform().GetLocalPosition().x,type == N::StartTimer ? 2.0f : 1.0f));
            if (type == N::StartTimer) {
                int stop = graph.AddNode(N::StopTimer).id;
                int stopEvent = graph.AddNode(N::EventCustom).id; graph.FindNode(stopEvent)->stringValue = "Stop";
                connect(graph,stopEvent,0,stop,0);
                assert(execute(graph,N::EventCustom,"Stop"));
                assert(runtime.Tick(graph,owner,nullptr,2.0f,error));
                assert(approximatelyEqual(owner.GetTransform().GetLocalPosition().x,2));
            }
            runtime.CancelTimers();
            assert(runtime.Tick(graph,owner,nullptr,2.0f,error));
        } else {
            assert(approximatelyEqual(owner.GetTransform().GetLocalPosition().x,1));
            if (type == N::Cooldown) {
                assert(runtime.Tick(graph,owner,nullptr,0.5f,error)); assert(execute(graph));
                assert(approximatelyEqual(owner.GetTransform().GetLocalPosition().x,2));
            }
            int reset = graph.AddNode(N::EventCustom).id; graph.FindNode(reset)->stringValue = "Reset";
            connect(graph,reset,0,gate,type == N::DoOnce ? 1 : 2);
            assert(execute(graph,N::EventCustom,"Reset")); assert(execute(graph));
            assert(approximatelyEqual(owner.GetTransform().GetLocalPosition().x,type == N::DoOnce ? 2.0f : 3.0f));
        }
    }
    // A second graph receives a named event, retains payload across a Delay, and uses sender output.
    Scene events("Custom Events Test"); events.SetRuntimeUpdateEnabled(true);
    auto& sender = events.CreateGameObject("Sender"); auto& receiver = events.CreateGameObject("Receiver");
    auto* sendScript = sender.AddComponent<VisualScriptComponent>(); auto* receiveScript = receiver.AddComponent<VisualScriptComponent>();
    auto& send = sendScript->GetGraph(); auto& receive = receiveScript->GetGraph(); send.Clear(); receive.Clear();
    int start = send.AddNode(N::EventStart).id;
    int find = send.AddNode(N::FindGameObject).id; send.FindNode(find)->stringValue = "Receiver";
    int emit = send.AddNode(N::SendCustomEvent).id; send.FindNode(emit)->floatValue = 12;
    connect(send,start,0,emit,0); connect(send,find,0,emit,1);
    int on = receive.AddNode(N::EventCustom).id;
    int delay = receive.AddNode(N::Delay).id; receive.FindNode(delay)->floatValue = 0.5f;
    int vector = receive.AddNode(N::MakeVector3).id;
    int setter = receive.AddNode(N::SetPosition).id;
    connect(receive,on,0,delay,0); connect(receive,delay,0,setter,0);
    connect(receive,on,1,vector,0); connect(receive,vector,0,setter,2); connect(receive,on,2,setter,1);
    events.Update(0.25f); assert(sendScript->GetLastError().empty());
    assert(approximatelyEqual(sender.GetTransform().GetLocalPosition().x,0));
    events.Update(0.25f); events.Update(0.25f);
    assert(approximatelyEqual(sender.GetTransform().GetLocalPosition().x,12));
    assert(receiveScript->GetLastError().empty());
    // Cyclic custom sends must stop after the scene's bounded dispatch budget.
    receive.DisconnectInput(delay,0);
    int echo = receive.AddNode(N::SendCustomEvent).id; connect(receive,on,0,echo,0);
    assert(events.QueueScriptEvent(receiver.GetId(),sender.GetId(),"Damage",1,error));
    events.Update(0.01f);
    assert(receiveScript->GetLastError().find("128") != std::string::npos);
    // Persist every new node, including named timer/event settings, and load it back.
    VisualScriptGraph all;
    for (int n=static_cast<int>(N::SubtractFloat);n<=static_cast<int>(N::SendCustomEvent);++n) { all.AddNode(static_cast<N>(n)); }
    const auto file=std::filesystem::temp_directory_path()/"CG2_RulesSelfTest.vscript";
    assert(all.Save(file.generic_string(),error));
    VisualScriptGraph loaded; assert(loaded.Load(file.generic_string(),error));
    assert(loaded.GetNodes().size()==17);
    for (size_t i=0;i<loaded.GetNodes().size();++i) {
        assert(loaded.GetNodes()[i].type==all.GetNodes()[i].type);
        assert(loaded.GetNodes()[i].stringValue==all.GetNodes()[i].stringValue);
        assert(loaded.GetNodes()[i].boolValue==all.GetNodes()[i].boolValue);
    }
    std::error_code removeError; std::filesystem::remove(file,removeError);
    OutputDebugStringA("Gameplay rule nodes self-test succeeded.\n");
}


// Persist annotation/group regressions in the engine's existing debug suite.
void RunCommentFrames() {
    using N = VisualScriptNodeType;
    using A = VisualScriptAuthoring;
    std::string error;
    VisualScriptGraph graph;
    const int a = graph.AddNode(N::EventStart, 200, 200).id;
    const int b = graph.AddNode(N::Translate, 600, 200).id;
    assert(graph.Connect(a, 0, b, 0));
    const int group = graph.AddCommentFrame().id;
    auto* frame = graph.FindCommentFrame(group);
    frame->title = "プレイヤー移動";
    frame->description = "速度は公開変数から取得\nWASDで移動";
    frame->moveMembers = true;
    assert(graph.SetGroupMembers(group, {a, b}, error));
    assert(graph.FitCommentFrame(group));
    const int other = graph.AddCommentFrame(1200, 100).id;
    const auto before = graph.ToJson();
    assert(!graph.SetGroupMembers(other, {a}, error) && graph.ToJson() == before);
    auto moved = graph;
    moved.MoveCommentSelection({group, group}, {a, a}, 80, 40);
    assert(moved.FindNode(a)->x == 280 && moved.FindNode(b)->x == 680);
    assert(moved.FindCommentFrame(group)->x == graph.FindCommentFrame(group)->x + 80);
    VisualScriptGraph loaded;
    assert(loaded.LoadFromJson(before, error) && loaded.ToJson() == before);
    auto invalid = graph;
    invalid.FindCommentFrame(other)->memberNodeIds = {a};
    assert(!loaded.LoadFromJson(invalid.ToJson(), error) && loaded.ToJson() == before);
    loaded.RemoveNode(a);
    assert(loaded.FindCommentFrame(group)->memberNodeIds == std::vector<int>{b});
    loaded.RemoveCommentFrame(group);
    assert(loaded.FindNode(b));

    VisualScriptGraph edited;
    EngineAPI::VisualScriptEdit batch(edited);
    auto fields = VisualScriptJson::Object();
    fields.object["moveMembers"] = VisualScriptJson::Boolean(true);
    batch.AddNode("start", N::EventStart).AddNode("move", N::Translate)
        .Connect({"start", "Next"}, {"move", "Execution"})
        .AddCommentFrame("movement", "移動")
        .SetCommentFrame("movement", fields)
        .SetGroupMembers("movement", {"start", "move"});
    A::Preview preview;
    assert(batch.Preview(edited, preview, error) && edited.GetNodes().empty());
    assert(A::Apply(edited, preview, error));
    assert(edited.GetCommentFrames().front().memberNodeIds.size() == 2);
    EngineAPI::VisualScriptEdit remove(edited);
    remove.RemoveCommentFrame(edited.GetCommentFrames().front().id);
    assert(remove.Preview(edited, preview, error));
    edited.GetCommentFrames().front().description = "外部変更";
    assert(!A::Apply(edited, preview, error));
    OutputDebugStringA("Comment/group persistence, membership, movement and shared API self-test succeeded.\n");
}


void RunFunctionGraphs() {
    using N = VisualScriptNodeType;
    using T = VisualScriptValueType;
    using A = VisualScriptAuthoring;
    VisualScriptGraph document;
    const auto id = document.AddFunction("ダメージ計算", true).id;
    const auto port = [](const char* key) { VisualScriptFunctionPort p; p.id=key;p.name=key;p.type=T::Float;return p; };
    auto* function = document.FindFunction(id);
    function->inputs = {port("attack"),port("defense")};
    function->outputs = {port("damage")};
    document.RefreshFunctionSignatures();
    auto& body = document.FindFunction(id)->graph;
    const int subtract = body.AddNode(N::SubtractFloat).id;
    assert(body.Connect(1,0,subtract,0));
    assert(body.Connect(1,1,subtract,1));
    assert(body.Connect(subtract,0,2,0));
    document.AddVariable(T::Float).name="Result";
    const int call = document.AddFunctionCall(*document.FindFunction(id)).id;
    const int attack = document.AddNode(N::FloatValue).id;
    const int defense = document.AddNode(N::FloatValue).id;
    document.FindNode(attack)->floatValue=10;
    document.FindNode(defense)->floatValue=3;
    const int start=document.AddNode(N::EventStart).id;
    const int set=document.AddNode(N::SetFloatVariable).id;
    document.FindNode(set)->stringValue="Result";
    assert(document.Connect(attack,0,call,0)&&document.Connect(defense,0,call,1));
    assert(document.Connect(start,0,set,0)&&document.Connect(call,0,set,1));
    assert(A::Validate(document).empty());
    std::string error;
    Scene scene;
    auto& owner=scene.CreateGameObject("Function test");
    VisualScriptRuntime runtime;
    runtime.ResetVariables(document);
    assert(runtime.ExecuteEvent(document,N::EventStart,owner,nullptr,0,error));
    assert(runtime.GetRuntimeVariables(&owner).at("Result").number==7);
    std::swap(document.FindFunction(id)->inputs[0],document.FindFunction(id)->inputs[1]);
    document.RefreshFunctionSignatures();
    assert(document.FindInputLink(call,0)->sourceNodeId==defense);
    assert(runtime.ExecuteEvent(document,N::EventStart,owner,nullptr,0,error));
    assert(runtime.GetRuntimeVariables(&owner).at("Result").number==7);
    VisualScriptGraph loaded;
    assert(loaded.LoadFromJson(document.ToJson(),error)&&loaded.ToJson()==document.ToJson());
    const auto before=loaded.ToJson();
    std::string extracted;
    assert(loaded.ExtractFunction("main",{call},"まとめた計算",true,extracted,error));
    runtime.ResetVariables(loaded);
    assert(runtime.ExecuteEvent(loaded,N::EventStart,owner,nullptr,0,error));
    assert(runtime.GetRuntimeVariables(&owner).at("Result").number==7);
    assert(!loaded.ExtractFunction("main",{start},"不正な選択",false,extracted,error));
    auto invalid=document;
    invalid.FindFunction(id)->graph.AddNode(N::Delay);
    assert(!A::Validate(invalid,false).empty());
    invalid=document;
    invalid.FindFunction(id)->graph.AddFunctionCall(*invalid.FindFunction(id));
    assert(!A::Validate(invalid,false).empty());
    assert(!before.empty());
    OutputDebugStringA("Function calculation, stable ports, persistence, extraction and validation self-test succeeded.\n");
}

void RunVisualScript() {
    RunFunctionGraphs();
    RunCommentFrames();
    RunPresentationNodes();
    RunGameUI();
    RunInputPhysicsNodes();
    RunVisualScriptRules();
    Scene scene("Visual Script Self Test");
    scene.SetRuntimeUpdateEnabled(true);
    GameObject& object = scene.CreateGameObject("Script Object");
    GameObject& target = scene.CreateGameObject("Target Object");
    auto* component = object.AddComponent<VisualScriptComponent>(nullptr);
    VisualScriptGraph& graph = component->GetGraph();
    graph.Clear();
    VisualScriptVariable& speed =
        graph.AddVariable(VisualScriptValueType::Float);
    speed.name = "Speed";
    speed.floatValue = 1.0f;

    auto& targetReference = graph.AddVariable(VisualScriptValueType::GameObject);
    targetReference.name = "TargetReference";
    component->GetObjectReferences()["TargetReference"] = target.GetId();

    const int startId = graph.AddNode(
        VisualScriptNodeType::EventStart, 20.0f, 20.0f).id;
    const int setSpeedId = graph.AddNode(
        VisualScriptNodeType::SetFloatVariable, 300.0f, 20.0f).id;
    graph.FindNode(setSpeedId)->stringValue = "Speed";
    const int fiveId = graph.AddNode(
        VisualScriptNodeType::FloatValue, 20.0f, 260.0f).id;
    graph.FindNode(fiveId)->floatValue = 5.0f;
    assert(graph.Connect(startId, 0, setSpeedId, 0));
    assert(graph.Connect(fiveId, 0, setSpeedId, 1));

    const int updateId = graph.AddNode(
        VisualScriptNodeType::EventUpdate, 20.0f, 520.0f).id;
    const int getSpeedId = graph.AddNode(
        VisualScriptNodeType::GetFloatVariable, 300.0f, 300.0f).id;
    graph.FindNode(getSpeedId)->stringValue = "Speed";
    const int greaterId = graph.AddNode(
        VisualScriptNodeType::GreaterFloat, 560.0f, 300.0f).id;
    graph.FindNode(greaterId)->floatValueB = 4.0f;
    const int branchId = graph.AddNode(
        VisualScriptNodeType::Branch, 300.0f, 520.0f).id;
    const int translateId = graph.AddNode(
        VisualScriptNodeType::Translate, 600.0f, 520.0f).id;
    graph.FindNode(translateId)->vectorValue = { 1.0f, 0.0f, 0.0f };
    graph.FindNode(translateId)->boolValue = false;
    assert(graph.Connect(updateId, 0, branchId, 0));
    assert(graph.Connect(getSpeedId, 0, greaterId, 0));
    assert(graph.Connect(greaterId, 0, branchId, 1));
    assert(graph.Connect(branchId, 0, translateId, 0));

    const int findId = graph.AddNode(
        VisualScriptNodeType::GetGameObjectVariable, 850.0f, 20.0f).id;
    graph.FindNode(findId)->stringValue = "TargetReference";
    const int moveTargetId = graph.AddNode(
        VisualScriptNodeType::TranslateGameObject, 1120.0f, 20.0f).id;
    graph.FindNode(moveTargetId)->vectorValue = { 0.0f, 2.0f, 0.0f };
    graph.FindNode(moveTargetId)->boolValue = false;
    const int secondStartId = graph.AddNode(
        VisualScriptNodeType::EventStart, 850.0f, 300.0f).id;
    assert(graph.Connect(secondStartId, 0, moveTargetId, 0));
    assert(graph.Connect(findId, 0, moveTargetId, 1));

    std::string connectionError;
    assert(!graph.Connect(fiveId, 0, translateId, 0, &connectionError));
    assert(!connectionError.empty());

    const std::filesystem::path scriptPath =
        std::filesystem::temp_directory_path() /
        "CG2_VisualScriptSelfTest.vscript";
    component->SetScriptPath(scriptPath.generic_string());
    assert(component->SaveGraph());
    VisualScriptGraph loadedGraph;
    std::string graphError;
    assert(loadedGraph.Load(scriptPath.generic_string(), graphError));
    assert(loadedGraph.GetNodes().size() == graph.GetNodes().size());
    assert(loadedGraph.GetLinks().size() == graph.GetLinks().size());
    assert(loadedGraph.GetVariables().size() == 2);
    assert(loadedGraph.GetVariables()[0].name == "Speed");

    scene.Update(1.0f / 60.0f);
    const Vector3 position = object.GetTransform().GetWorldPosition();
    assert(std::abs(position.x - 1.0f) < 0.0001f);
    assert(std::abs(position.y) < 0.0001f);
    assert(std::abs(position.z) < 0.0001f);
    assert(std::abs(target.GetTransform().GetWorldPosition().y - 2.0f) <
        0.0001f);
    assert(component->GetLastError().empty());

    // 衝突イベントの「相手」GameObject出力をアクションへ渡せる。
    Scene collisionScene("Visual Script Collision Self Test");
    collisionScene.SetRuntimeUpdateEnabled(true);
    GameObject& trigger = collisionScene.CreateGameObject("Trigger");
    ColliderComponent* triggerCollider = trigger.AddComponent<ColliderComponent>(
        nullptr, -1, ColliderComponent::ColliderType::Sphere);
    triggerCollider->SetTrigger(true);
    auto* collisionScript =
        trigger.AddComponent<VisualScriptComponent>(nullptr);
    VisualScriptGraph& collisionGraph = collisionScript->GetGraph();
    collisionGraph.Clear();
    const int collisionEventId = collisionGraph.AddNode(
        VisualScriptNodeType::EventCollisionEnter, 20.0f, 20.0f).id;
    const int collisionMoveId = collisionGraph.AddNode(
        VisualScriptNodeType::TranslateGameObject, 320.0f, 20.0f).id;
    collisionGraph.FindNode(collisionMoveId)->vectorValue =
        { 0.0f, 3.0f, 0.0f };
    collisionGraph.FindNode(collisionMoveId)->boolValue = false;
    assert(collisionGraph.Connect(collisionEventId, 0, collisionMoveId, 0));
    assert(collisionGraph.Connect(collisionEventId, 1, collisionMoveId, 1));
    GameObject& collisionTarget =
        collisionScene.CreateGameObject("Collision Target");
    ColliderComponent* targetCollider =
        collisionTarget.AddComponent<ColliderComponent>(
            nullptr, -1, ColliderComponent::ColliderType::Sphere);
    targetCollider->SetTrigger(true);
    collisionScene.Update(1.0f / 60.0f);
    assert(std::abs(
        collisionTarget.GetTransform().GetWorldPosition().y - 3.0f) <
        0.0001f);
    assert(collisionScript->GetLastError().empty());

    SceneSerializer serializer;
    serializer.Initialize(nullptr, nullptr, nullptr, -1, {});
    std::string json;
    std::string message;
    assert(serializer.SerializeToString(scene, json, message));
    assert(json.find("\"type\": \"VisualScript\"") != std::string::npos);
    Scene restored("Restored Visual Script Self Test");
    assert(serializer.DeserializeFromString(restored, json, message));
    const GameObject* restoredObject = restored.FindGameObject("Script Object");
    assert(restoredObject != nullptr);
    const VisualScriptComponent* restoredComponent =
        restoredObject->GetComponent<VisualScriptComponent>();
    assert(restoredComponent != nullptr);
    assert(restoredComponent->GetScriptPath() == scriptPath.generic_string());
    assert(restoredComponent->GetObjectReferences().at("TargetReference") == target.GetId());
    assert(restoredComponent->GetGraph().FindVariable("TargetReference")->type == VisualScriptValueType::GameObject);

    std::error_code removeError;
    std::filesystem::remove(scriptPath, removeError);
    OutputDebugStringA("Visual Script self-test succeeded.\n");
}

void RunSkeletalAnimation() {
    char enabled[2]{};
    if (GetEnvironmentVariableA(
        "CG2_SKELETAL_SELF_TEST",
        enabled,
        static_cast<DWORD>(std::size(enabled))) == 0) {
        return;
    }

    const std::filesystem::path modelPath =
        "externals/assimp/test/models/glTF2/simple_skin/simple_skin.gltf";
    assert(std::filesystem::exists(modelPath));
    Model model;
    std::vector<TextureVertexData> vertices;
    std::vector<uint32_t> indices;
    std::string texturePath;
    assert(model.LoadModelFile(
        modelPath.generic_string(), vertices, indices, texturePath));
    assert(!vertices.empty() && !indices.empty());
    assert(model.GetBoneCount() > 0);
    assert(model.GetAnimationCount() > 0);
    const ModelAnimationClip* clip = model.GetAnimation(0);
    assert(clip != nullptr && clip->durationSeconds > 0.0f);
    ModelPose pose;
    assert(model.EvaluateAnimation(0, clip->durationSeconds * 0.5f, pose));
    assert(pose.nodeModelTransforms.size() == model.GetNodeCount());
    OutputDebugStringA("Skeletal animation self-test succeeded.\n");
}

void RunPrefab(
    Scene& scene,
    PrefabManager& prefabManager,
    AssetManager& assetManager) {
    char enabled[2]{};
    if (GetEnvironmentVariableA(
        "CG2_PREFAB_SELF_TEST",
        enabled,
        static_cast<DWORD>(std::size(enabled))) == 0) {
        return;
    }

    const std::filesystem::path prefabPath =
        "Resources/Prefabs/__PrefabSelfTest.prefab";
    std::filesystem::path metaPath = prefabPath;
    metaPath += ".meta";
    std::error_code errorCode;
    std::filesystem::remove(prefabPath, errorCode);
    errorCode.clear();
    std::filesystem::remove(metaPath, errorCode);
    assetManager.RefreshAssets();

    GameObject& source = scene.CreateGameObject("Prefab Self Test");
    GameObject& firstChild = scene.CreateGameObject("First Child");
    assert(firstChild.SetParent(&source));
    std::string message;
    const std::string prefabGuid = prefabManager.SavePrefab(
        source, prefabPath.generic_string(), message);
    assert(!prefabGuid.empty());

    GameObject* firstInstance = prefabManager.Instantiate(
        scene, prefabGuid, nullptr, message);
    GameObject* secondInstance = prefabManager.Instantiate(
        scene, prefabGuid, nullptr, message);
    assert(firstInstance != nullptr && secondInstance != nullptr);
    firstInstance->GetTransform().GetLocalTransform().translate.x = 10.0f;
    secondInstance->GetTransform().GetLocalTransform().translate.x = 20.0f;

    const GameObject::Id instanceIds[] = {
        source.GetId(), firstInstance->GetId(), secondInstance->GetId()
    };
    GameObject& addedChild = scene.CreateGameObject("Added Child");
    assert(addedChild.SetParent(&source));
    firstChild.SetName("Updated Child");
    assert(prefabManager.ApplyPrefab(scene, source, message));

    const float expectedPositions[] = { 0.0f, 10.0f, 20.0f };
    GameObject::Id previousFirstChildIds[std::size(instanceIds)]{};
    for (size_t index = 0; index < std::size(instanceIds); ++index) {
        GameObject* instance = scene.FindGameObject(instanceIds[index]);
        assert(instance != nullptr);
        assert(instance->GetChildren().size() == 2);
        assert(instance->GetChildren()[0]->GetName() == "Updated Child");
        previousFirstChildIds[index] = instance->GetChildren()[0]->GetId();
        assert(instance->GetTransform().GetLocalTransform().translate.x ==
            expectedPositions[index]);
        const PrefabInstanceComponent* marker =
            instance->GetComponent<PrefabInstanceComponent>();
        assert(marker != nullptr && marker->GetPrefabGuid() == prefabGuid);
    }

    // Property overrides survive updates; selective revert clears only the override.
    firstInstance=scene.FindGameObject(instanceIds[1]);
    firstInstance->GetTransform().GetLocalTransform().scale={2,2,2};
    std::vector<PrefabOverrideService::Change> changes;std::string revision;
    assert(prefabManager.GetChanges(*firstInstance,changes,revision,message));
    std::vector<std::string> selectedChanges;
    for(const auto& change:changes)if(change.property=="Transform.LocalScale")selectedChanges.push_back(change.id);
    assert(selectedChanges.size()==1);
    PrefabManager::Preview preview;std::vector<PrefabFileChange> changedFiles;
    assert(prefabManager.PreviewEdit(scene,*firstInstance,PrefabManager::EditOperation::Revert,selectedChanges,preview,message));
    assert(firstInstance->GetTransform().GetLocalTransform().scale.x==2);
    assert(prefabManager.CommitEdit(scene,preview,changedFiles,message));
    assert(scene.FindGameObject(instanceIds[1])->GetTransform().GetLocalTransform().scale.x==1);

    // Editor外で.prefabが書き換わった場合も、更新時刻の監視で全実体へ反映する。
    {
        std::ofstream externalEdit(prefabPath, std::ios::app);
        externalEdit << '\n';
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    prefabManager.Update(scene);
    for (size_t index = 0; index < std::size(instanceIds); ++index) {
        GameObject* instance = scene.FindGameObject(instanceIds[index]);
        assert(instance != nullptr && instance->GetChildren().size() == 2);
        assert(instance->GetChildren()[0]->GetId() ==
            previousFirstChildIds[index]);
    }

    for (const GameObject::Id id : instanceIds) {
        if (GameObject* instance = scene.FindGameObject(id)) {
            scene.DestroyGameObjectImmediate(*instance);
        }
    }
    std::filesystem::remove(prefabPath, errorCode);
    errorCode.clear();
    std::filesystem::remove(metaPath, errorCode);
    assetManager.RefreshAssets();
    OutputDebugStringA("Prefab self-test succeeded.\n");
}

void RunPlayMode(
    Scene& editScene,
    PlayModeManager& playModeManager,
    LightingManager& lightingManager) {
    char enabled[2]{};
    if (GetEnvironmentVariableA(
        "CG2_PLAY_MODE_SELF_TEST",
        enabled,
        static_cast<DWORD>(std::size(enabled))) == 0) {
        return;
    }

    assert(!editScene.GetGameObjects().empty());
    const size_t editObjectCount = editScene.GetGameObjects().size();
    const GameObject& originalObject = *editScene.GetGameObjects().front();
    const GameObject::Id originalId = originalObject.GetId();
    const std::string originalName = originalObject.GetName();
    const Vector3 originalPosition =
        originalObject.GetTransform().GetLocalTransform().translate;
    const uint32_t directionalLightCount =
        lightingManager.GetDirectionalLightCount();
    const uint32_t pointLightCount = lightingManager.GetPointLightCount();
    const LightingMode originalLightingMode =
        lightingManager.GetLightingMode();
    lightingManager.SetLightingMode(LightingMode::Lambert);

    std::string message;
    assert(playModeManager.StartPlay(editScene, message));
    assert(playModeManager.IsPlaying());
    Scene& playScene = playModeManager.GetActiveScene(editScene);
    assert(&playScene != &editScene);
    assert(playScene.IsRuntimeUpdateEnabled());
    // Edit側を停止してからPlay側を登録するため、ライト数は二重にならない。
    assert(lightingManager.GetDirectionalLightCount() ==
        directionalLightCount);
    assert(lightingManager.GetPointLightCount() == pointLightCount);
    assert(lightingManager.GetLightingMode() == LightingMode::Lambert);

    // 実行用Sceneだけを書き換え、編集用Sceneへ変更が漏れないことを確認する。
    GameObject* runtimeObject = playScene.FindGameObject(originalId);
    assert(runtimeObject != nullptr);
    runtimeObject->SetName("Runtime Modified Object");
    runtimeObject->GetTransform().GetLocalTransform().translate.x += 100.0f;
    playScene.CreateGameObject("Runtime Only Object");
    lightingManager.SetLightingMode(LightingMode::HalfLambert);
    playScene.Update(1.0f / 60.0f);
    assert(editScene.FindGameObject("Runtime Only Object") == nullptr);

    assert(playModeManager.StopPlay(editScene, message));
    assert(!playModeManager.IsPlaying());
    assert(!editScene.IsRuntimeUpdateEnabled());
    assert(lightingManager.GetDirectionalLightCount() ==
        directionalLightCount);
    assert(lightingManager.GetPointLightCount() == pointLightCount);
    assert(lightingManager.GetLightingMode() == LightingMode::Lambert);
    assert(editScene.GetGameObjects().size() == editObjectCount);
    const GameObject* restoredObject = editScene.FindGameObject(originalId);
    assert(restoredObject != nullptr);
    assert(restoredObject->GetName() == originalName);
    const Vector3 restoredPosition =
        restoredObject->GetTransform().GetLocalTransform().translate;
    assert(restoredPosition.x == originalPosition.x);
    assert(restoredPosition.y == originalPosition.y);
    assert(restoredPosition.z == originalPosition.z);
    assert(editScene.FindGameObject("Runtime Only Object") == nullptr);
    lightingManager.SetLightingMode(originalLightingMode);
    OutputDebugStringA("Play Mode self-test succeeded.\n");
}

} // namespace DebugSelfTests

#endif
