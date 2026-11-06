#include "AssetManager.h"
#include "CameraComponent.h"
#include "CharacterMotorComponent.h"
#include "DirectXCommon.h"
#include "Engine.h"
#include "GameplayTemplates.h"
#include "Graphics.h"
#include "InputManager.h"
#include "PlayerCameraRig.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "VisualScriptComponent.h"
#include <crtdbg.h>
#include <d3d12sdklayers.h>
#include <iostream>
void Check(bool b, const std::string &e) {
  if (!b)
    throw std::runtime_error(e);
}
int main() {
  std::cout.setf(std::ios::unitbuf);
  _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
  try {
    Engine engine;
    engine.Initialize(GetModuleHandle(nullptr), SW_HIDE);
    auto *graphics = engine.GetGraphics();
    auto *assets = engine.GetAssetManager();
    auto *input = engine.GetInputManager();
    std::string error;
    GameplayTemplates::Options options;
    options.kind = PlayerControls::Kind::FirstPerson3D;
    GameplayTemplates::ApplyKindDefaults(options);
    options.name = "CameraTest";
    options.camera.lockPointer = false;
    AssetFileOperations::Plan files;
    Check(GameplayTemplates::PreviewTestScene(*assets, "Resources/Test",
                                              options, files, error) &&
              AssetFileOperations::Apply(files, *assets, error),
          error);
    Scene scene;
    scene.SetAssetManager(assets);
    SceneSerializer serializer;
    const int white = graphics->LoadTexture("Resources/White.png");
    serializer.Initialize(assets, graphics, input, white,
                          assets->FindGuidByPath("Resources/White.png"));
    Check(serializer.Load(scene, "Resources/Test/CameraTest_Test.json", error),
          error);
    auto *player = scene.FindGameObject("CameraTest");
    auto *script = player->GetComponent<VisualScriptComponent>();
    auto *rig = player->GetComponent<PlayerCameraRig>();
    auto *cameraObject = scene.FindGameObject(rig->cameraId);
    auto *camera = cameraObject->GetComponent<CameraComponent>();
    auto &parent = scene.CreateGameObject("Rotated Parent");
    parent.GetTransform().SetLocalRotation({0, .35f, 0});
    Check(player->SetParent(&parent, false), "Parent");
    player->GetTransform().SetLocalRotation({0, .4f, 0});
    auto *original =
        scene.CreateGameObject("Original Camera")
            .AddComponent<CameraComponent>(graphics->GetDebugCamera(), input,
                                           graphics->GetLightingManager());
    original->SetInputEnabled(false);
    scene.SetRuntimeUpdateEnabled(true);
    InputManager::FrameState frame;
    auto *dx = graphics->Renderer().Device().dx;
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;
    dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&messages));
    if (messages) {
      messages->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, FALSE);
      messages->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, FALSE);
      messages->ClearStoredMessages();
    }
    for (int i = 0; i < 40; ++i) {
      frame.keyboard[DIK_W] = i > 5 ? 0x80 : 0;
      frame.connected = true;
      frame.gamepad.Gamepad.sThumbRX = 10000;
      input->RestoreFrameState(frame);
      for (const auto &[name, bindings] : input->GetActionBindings())
        frame.actions[name] = input->EvaluateBindings(bindings);
      input->RestoreFrameState(frame);
      scene.Update(1.f / 60);
      if (!script->GetRuntimeErrors().empty())
        throw std::runtime_error(script->GetRuntimeErrors().front().message);
      Check(script->GetLastError().empty(), script->GetLastError());
      const auto actual = cameraObject->GetTransform().GetWorldPosition(),
                 body = player->GetTransform().GetWorldPosition();
      Check(
          (actual - (body + Vector3{0, options.camera.eyeHeight, 0})).Length() <
              .005f,
          "Parented camera ignored graph pose");
      frame.previousKeyboard = frame.keyboard;
      frame.previousGamepad = frame.gamepad;
      graphics->BeginDraw();
      Check(graphics->RenderSceneView(scene, 640, 360, false),
            "Controller scene rendering failed");
      graphics->EndDraw();
    }
    const auto m = cameraObject->GetTransform().GetWorldMatrix();
    Vector3 forward{m.m[2][0], 0, m.m[2][2]};
    forward.Normalize();
    auto velocity =
        player->GetComponent<CharacterMotorComponent>()->GetState().velocity;
    velocity.y = 0;
    velocity.Normalize();
    Check(Vector3::Dot(forward, velocity) > .97f,
          "Camera-relative movement faces the wrong direction");
    script->SetEnabled(false);
    Check(original->IsEnabled() && !camera->IsEnabled(),
          "Disabling graph failed to release camera ownership");
    graphics->FlushGpu();
    if (messages)
      for (UINT64 i = 0; i < messages->GetNumStoredMessages(); ++i) {
        SIZE_T n = 0;
        messages->GetMessage(i, nullptr, &n);
        std::vector<uint8_t> data(n);
        auto *message = reinterpret_cast<D3D12_MESSAGE *>(data.data());
        messages->GetMessage(i, message, &n);
        Check(message->Severity != D3D12_MESSAGE_SEVERITY_ERROR &&
                  message->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION,
              message->pDescription);
      }
    std::cout
        << "PASS GPU rendering, graph camera/gamepad look, rotated parent, "
           "camera-relative movement and camera ownership cleanup\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << "FAIL " << e.what() << "\n";
    return 1;
  }
}
