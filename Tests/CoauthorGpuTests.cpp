#include "AssetGuideComponent.h"
#include "AssetManager.h"
#include "AssetTestSession.h"
#include "CoauthorData.h"
#include "DirectXCommon.h"
#include "Engine.h"
#include "Graphics.h"
#include "PrefabManager.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "TransformComponent.h"
#include "VisualScriptComponent.h"
#include <crtdbg.h>
#include <cstring>
#include <d3d12sdklayers.h>
#include <iostream>
void Check(bool ok, const std::string &error) {
  if (!ok)
    throw std::runtime_error(error);
}
std::vector<uint8_t>
ReadRGBA(Graphics &graphics,
         const std::shared_ptr<Rendering::RenderTexture> &texture) {
  auto *dx = graphics.Renderer().Device().dx;
  auto *commands = dx->GetCommandList();
  const auto desc = texture->native->GetDesc();
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
  UINT64 bytes = 0;
  dx->GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr,
                                         nullptr, &bytes);
  auto readback = graphics.Renderer().Device().resources.Buffer(
      bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST,
      D3D12_HEAP_TYPE_READBACK);
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition = {texture->native.Get(),
                        D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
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
  void *data = nullptr;
  Check(SUCCEEDED(readback->Map(0, nullptr, &data)), "Palette readback");
  std::vector<uint8_t> result(static_cast<size_t>(desc.Width) * desc.Height *
                              4);
  for (UINT y = 0; y < desc.Height; ++y)
    std::memcpy(result.data() + static_cast<size_t>(y) * desc.Width * 4,
                static_cast<const uint8_t *>(data) + footprint.Offset +
                    static_cast<size_t>(y) * footprint.Footprint.RowPitch,
                static_cast<size_t>(desc.Width) * 4);
  readback->Unmap(0, nullptr);
  return result;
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
    auto *prefabs = engine.GetPrefabManager();
    std::string error;
    auto *dx = graphics->Renderer().Device().dx;
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;
    dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&messages));
    if (messages) {
      messages->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, FALSE);
      messages->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, FALSE);
      messages->ClearStoredMessages();
    }
    Scene edit;
    edit.SetAssetManager(assets);
    edit.SetMediaServices(engine.GetAudioManager(),
                          graphics->GetShaderManager());
    auto guid =
        assets->FindGuidByPath("Resources/Starters/Action3D/Enemy.prefab");
    auto *enemy = prefabs->Instantiate(edit, guid, nullptr, error);
    Check(enemy != nullptr, error);
    auto *component = enemy->GetComponent<AssetGuideComponent>();
    Check(component != nullptr, "Guide missing");
    Coauthor::Json json;
    Coauthor::Guide guide;
    Check(Coauthor::Load(*assets, component->guideGuid, "AssetGuide", json,
                         error) &&
              Coauthor::Read(json, guide, error),
          error);
    SceneSerializer serializer;
    serializer.Initialize(assets, nullptr, nullptr, -1, {});
    std::string original;
    Check(serializer.SerializeToString(edit, original, error), error);
    AssetTestSession test;
    Check(test.Open(*enemy, guide, error), error);
    Check(test.Step(0, error), error);
    graphics->BeginDraw();
    auto image = graphics->RenderMaterialPreview(*test.World(), 0, .4f, .3f, 7,
                                                 {.04f, .04f, .04f, 1}, 1, 2,
                                                 false, {}, {}, error, 256);
    Check(image != nullptr, error);
    auto before = ReadRGBA(*graphics, image);
    const auto damage =
        assets->FindGuidByPath("Resources/Starters/Action3D/Damage.event.json");
    Check(test.World()->QueueTypedEvent(
              test.Subject()->GetId(), test.Target()->GetId(), damage,
              {{"amount", VisualScriptParameterValue::Float(10)}}, error) != 0,
          error);
    Check(test.Step(0, error), error);
    auto changed = graphics->RenderMaterialPreview(
        *test.World(), 0, .4f, .3f, 7, {.04f, .04f, .04f, 1}, 1, 2, false, {},
        {}, error, 256);
    Check(changed != nullptr, error);
    auto after = ReadRGBA(*graphics, changed);
    size_t different = 0;
    for (size_t i = 0; i < before.size(); i += 4)
      if (before[i] != after[i] || before[i + 1] != after[i + 1] ||
          before[i + 2] != after[i + 2])
        ++different;
    Check(different > 5, "GPU preview did not display damage color");
    for (int i = 0; i < 15; ++i)
      Check(test.Step(1.f / 60, error), error);
    test.Pause(true);
    Check(test.Reset(error) && test.Step(0, error), error);
    test.Stop();
    std::string final;
    Check(serializer.SerializeToString(edit, final, error) && final == original,
          "GPU test mutated edit scene");
    graphics->EndDraw();
    graphics->FlushGpu();
    if (messages)
      for (UINT64 i = 0; i < messages->GetNumStoredMessages(); ++i) {
        SIZE_T size = 0;
        messages->GetMessage(i, nullptr, &size);
        std::vector<uint8_t> buffer(size);
        auto *m = reinterpret_cast<D3D12_MESSAGE *>(buffer.data());
        messages->GetMessage(i, m, &size);
        Check(m->Severity != D3D12_MESSAGE_SEVERITY_ERROR &&
                  m->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION,
              m->pDescription);
      }
    std::cout << "PASS: isolated asset gameplay preview, visible GPU damage "
                 "color, frame/reset/stop, edit-data preservation and clean "
                 "D3D12 diagnostics\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
  }
}
