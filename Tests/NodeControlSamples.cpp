#include "AssetManager.h"
#include "GameplayTemplates.h"
#include "Graphics.h"
#include "PrefabManager.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptJson.h"
#include <filesystem>
#include <iostream>
void Check(bool b, const std::string &e) {
  if (!b)
    throw std::runtime_error(e);
}
void RefreshMeta(const std::string &path) {
  using namespace VisualScriptJson;
  std::string text, meta, error;
  Check(VisualScriptAuthoring::ReadText(path, text, error) &&
            VisualScriptAuthoring::ReadText(path + ".meta", meta, error),
        error);
  JsonValue j;
  Check(JsonParser(meta).Parse(j, error), error);
  j.object["fileSize"] = Number(static_cast<double>(text.size()));
  j.object["contentHash"] =
      String(VisualScriptAuthoring::TextRevision(text).substr(8));
  Check(VisualScriptAuthoring::WriteText(path + ".meta", Dump(j, true), error),
        error);
}
int main() {
  try {
    const std::string root = "Resources/Samples/NodeControls";
    Check(!std::filesystem::exists(root),
          "Sample folder already exists; refusing to overwrite.");
    Graphics graphics;
    AssetManager assets;
    Check(assets.Initialize(&graphics, "Resources"), assets.GetLastError());
    PrefabManager prefabs;
    prefabs.Initialize(&assets, &graphics, nullptr);
    SceneSerializer serializer;
    serializer.Initialize(&assets, &graphics, nullptr, -1, {});
    std::string error;
    const char *names[] = {"TopDown2D", "Platformer2D", "Movement3D",
                           "FirstPerson3D"};
    for (int kind = 0; kind < 4; ++kind) {
      GameplayTemplates::Options options;
      options.kind = static_cast<PlayerControls::Kind>(kind);
      GameplayTemplates::ApplyKindDefaults(options);
      options.name = names[kind];
      const auto folder = root + "/" + names[kind];
      AssetFileOperations::Plan plan;
      Check(GameplayTemplates::PreviewTestScene(assets, folder, options, plan,
                                                error) &&
                AssetFileOperations::Apply(plan, assets, error),
            error);
      Scene scene;
      scene.SetAssetManager(&assets);
      scene.SetPrefabManager(&prefabs);
      const auto path = folder + "/" + names[kind] + "_Test.json";
      Check(serializer.Load(scene, path, error), error);
      auto *player = scene.FindGameObject(names[kind]);
      Check(player != nullptr, "Sample player missing");
      const auto guid = prefabs.SavePrefab(
          *player, folder + "/" + names[kind] + ".prefab", error);
      Check(!guid.empty(), error);
      Check(serializer.Save(scene, path, error), error);
      RefreshMeta(path);
      std::cout << "Installed " << folder << "\n";
    }
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
}
