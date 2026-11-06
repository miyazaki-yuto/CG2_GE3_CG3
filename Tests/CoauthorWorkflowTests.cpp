#include "AssetCustomizationService.h"
#include "AssetGuideComponent.h"
#include "AssetManager.h"
#include "AssetTestSession.h"
#include "CharacterMotorComponent.h"
#include "CoauthorAssetService.h"
#include "CoauthorEditor.h"
#include "Editor.h"
#include "EditorHistory.h"
#include "Graphics.h"
#include "PrefabInstanceComponent.h"
#include "PrimitiveRendererComponent.h"
#include "PrefabManager.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "SettingBindingService.h"
#include "StarterPackageService.h"
#include "TransformComponent.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptComponent.h"
#include "externals/imgui/imgui.h"
#include <crtdbg.h>
#include <filesystem>
#include <iostream>
using namespace VisualScriptJson;
void Check(bool ok, const std::string &error) {
  if (!ok)
    throw std::runtime_error(error);
}
int main(int argc, char **argv) {
  std::cout.setf(std::ios::unitbuf);
  _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
  try {
    Graphics graphics;
    AssetManager assets;
    Check(assets.Initialize(&graphics, "Resources"), assets.GetLastError());
    std::string error;
    const bool install = argc > 1 && std::string(argv[1]) == "--install";
    std::vector<StarterPackageService::Plan> games(2);
    for (int kind = 0; kind < 2; ++kind) {
      const std::string folder =
          std::string(install ? "Resources/Starters/"
                              : "Resources/TestStarters/") +
          (kind == 0 ? "Action2D" : "Action3D");
      Check(StarterPackageService::Builtin(assets, kind, folder, games[kind],
                                           error),
            error);
      Check(!std::filesystem::exists(folder + "/Game.starter.json"),
            "Preview wrote files");
      Check(StarterPackageService::Apply(assets, games[kind], error), error);
      GameProject project;
      Check(project.Add(games[kind].project.sceneOrder[0], error) &&
                project.Add(games[kind].project.sceneOrder[1], error) &&
                project.Add(games[kind].project.sceneOrder[2], error),
            error);
      Check(project.ValidateAssets(assets, error), error);
      std::cout << "PASS starter " << kind << " / "
                << games[kind].files.files.size() << " files\n";
    }
    StarterPackageService::Plan removed;
    Check(!StarterPackageService::Builtin(assets, 2,
                                          "Resources/RemovedStarter", removed,
                                          error) &&
              !error.empty() && removed.files.files.empty() &&
              !std::filesystem::exists("Resources/RemovedStarter"),
          "Removed starter must be rejected without creating files");
    if (install) {
      std::cout << "Installed editable starters under Resources/Starters\n";
      return 0;
    }
    SceneSerializer serializer;
    serializer.Initialize(&assets, nullptr, nullptr, -1, {});
    PrefabManager prefabs;
    prefabs.Initialize(&assets, nullptr, nullptr);
    Scene scene;
    scene.SetAssetManager(&assets);
    scene.SetPrefabManager(&prefabs);
    auto *manifest = assets.FindAsset(games[1].manifest);
    Check(manifest != nullptr, "Manifest GUID");
    const auto rootFolder =
        std::filesystem::path(manifest->filePath).parent_path();
    const auto enemyGuid =
        assets.FindGuidByPath((rootFolder / "Enemy.prefab").generic_string());
    const auto damageGuid = assets.FindGuidByPath(
        (rootFolder / "Damage.event.json").generic_string());
    auto *a = prefabs.Instantiate(scene, enemyGuid, nullptr, error);
    Check(a != nullptr, error);
    auto aId = a->GetId();
    auto *b = prefabs.Instantiate(scene, enemyGuid, nullptr, error);
    Check(b != nullptr, error);
    const auto bId = b->GetId();
    auto &player = scene.CreateGameObject("Player");
    player.SetTag("Player");
    auto *guideComponent = a->GetComponent<AssetGuideComponent>();
    Check(guideComponent != nullptr, "Guide not persisted in prefab");
    Coauthor::Json guideJson;
    Coauthor::Guide guide;
    Check(Coauthor::Load(assets, guideComponent->guideGuid, "AssetGuide",
                         guideJson, error) &&
              Coauthor::Read(guideJson, guide, error),
          error);
    auto field = [&](const std::string &variable) -> Coauthor::GuideField {
      auto *definition =
          a->GetComponent<VisualScriptComponent>()->GetGraph().FindVariable(
              variable);
      Check(definition != nullptr, "Variable missing");
      for (const auto &f : guide.fields)
        if (f.target.kind == "variable" && f.target.field == definition->id)
          return f;
      throw std::runtime_error("Guide target missing");
    };
    auto speed = field("Speed"), hp = field("MaxHP"), target = field("Target");
    SettingBindingService::Plan plan;
    Check(
        SettingBindingService::Preview(
            *a,
            {{speed, Number(3)},
             {hp, Number(40)},
             {target, VisualScriptParameters::ValueJson(
                          VisualScriptParameterValue::Object(player.GetId()))}},
            plan, error),
        error);
    EditorHistory history;
    history.Initialize(&serializer);
    std::string before;
    Check(history.Capture(scene, before, error) &&
              SettingBindingService::Apply(*a, plan, error) &&
              history.Commit(scene, "Guided settings", before, aId, aId, error),
          error);
    SettingBindingService::Value v;
    Check(SettingBindingService::Get(*b, hp.target, v, error) &&
              v.data.number == 20,
          "Instances share overrides");
    uint64_t selected = aId;
    Check(history.Undo(scene, selected, error), error);
    a = scene.FindGameObject(aId);
    b = scene.FindGameObject(bId);
    Check(SettingBindingService::Get(*a, hp.target, v, error) &&
              v.data.number == 20,
          "Batch Undo failed");
    Check(history.Redo(scene, selected, error), error);
    a = scene.FindGameObject(aId);
    b = scene.FindGameObject(bId);
    Check(SettingBindingService::Get(*a, hp.target, v, error) &&
              v.data.number == 40,
          "Batch Redo failed");

    for (const auto &motorField : guide.fields)
      if (motorField.target.kind == "component" &&
          motorField.target.componentType == "CharacterMotor" &&
          motorField.target.field == "speed") {
        SettingBindingService::Value inherited;
        Check(SettingBindingService::Get(*a, motorField.target, inherited,
                                         error) &&
                  !inherited.overridden&&inherited.source=="Prefabを継承",
              "Prefab component inheritance was lost");
        SettingBindingService::Plan motorChange;
        Check(SettingBindingService::Preview(*a, {{motorField, Number(9)}},
                                             motorChange, error) &&
                  SettingBindingService::Apply(*a, motorChange, error),
              error);
        Check(SettingBindingService::Get(*a, motorField.target, inherited,
                                         error) &&
                  inherited.overridden,
              "Component override was not identified");
        Check(SettingBindingService::Reset(*a, motorField.target, error) &&
                  SettingBindingService::Get(*a, motorField.target, inherited,
                                             error) &&
                  inherited.data.number == 2 && !inherited.overridden,
              "Component reset did not use prefab value");
      }
    std::string edited;
    Check(serializer.SerializeToString(scene, edited, error), error);
    AssetTestSession test;
    Check(test.Open(*a, guide, error), error);
    Check(test.World() != &scene && test.Subject() != a,
          "Test used source objects");
    Check(test.Step(0, error), error);
    const float start = test.Subject()->GetTransform().GetPosition().x;
    for (int i = 0; i < 30; ++i)
      Check(test.Step(1.f / 60, error), error);
    Check(test.Subject()->GetTransform().GetPosition().x > start + .05f,
          "Guided enemy did not follow dummy player");
    auto *tested = test.Subject()->GetComponent<VisualScriptComponent>();
    Check(tested->GetRuntimeVariables().at("HP").number == 40,
          "Instance HP not honored");
    Check(test.World()->QueueTypedEvent(
              test.Subject()->GetId(), test.Target()->GetId(), damageGuid,
              {{"amount", VisualScriptParameterValue::Float(10)}}, error) != 0,
          error);
    Check(test.Step(0, error), error);
    Check(tested->GetRuntimeVariables().at("HP").number == 30,
          "Typed damage failed");
    Check(!tested->GetExplanations().empty(),
          "Actual condition explanation missing");
    test.Pause(true);
    auto frame = test.World()->GetGameSession()->GetRuntimeFrame();
    Check(test.Step(1.f / 60, error) &&
              test.World()->GetGameSession()->GetRuntimeFrame() == frame + 1,
          "Single frame failed");
    Check(test.Reset(error) && test.Step(0, error), error);
    Check(test.Subject()
                  ->GetComponent<VisualScriptComponent>()
                  ->GetRuntimeVariables()
                  .at("HP")
                  .number == 40,
          "Reset kept runtime HP");
    Check(test.World()->QueueTypedEvent(
              test.Subject()->GetId(), 0, damageGuid,
              {{"amount", VisualScriptParameterValue::Float(100)}}, error) != 0,
          error);
    Check(test.Step(0, error) && !test.Subject(), "Enemy did not die in test");
    test.Stop();
    std::string after;
    Check(serializer.SerializeToString(scene, after, error) &&
              before != edited && after == edited,
          "Independent test changed edit data");
    Check(history.Capture(scene, before, error), error);
    Check(SettingBindingService::AddRequirements(
              *a, {{"camera", "self", "PlayerCameraRig", "Camera"}}, error) &&
              history.Commit(scene, "Requirements", before, aId, aId, error),
          error);
    Check(history.Undo(scene, selected, error), error);
    a = scene.FindGameObject(aId);
    // Customize without losing stable guide targets, then place in another
    // scene.
    Check(AssetCustomizationService::Begin(
              *a->GetComponent<VisualScriptComponent>(), error),
          error);
    AssetCustomizationService::Options options;
    options.folder = "Resources/MyAssets";
    options.name = "MyEnemy";
    options.hierarchy = true;
    options.switchInstance = true;
    AssetCustomizationService::Plan custom;
    Check(AssetCustomizationService::Preview(*a, assets, serializer, options,
                                             custom, error) &&
              AssetCustomizationService::Commit(*a, assets, serializer,
                                                &prefabs, custom, error),
          error);
    std::set<std::string> componentIds;for(const auto& c:a->GetComponents())Check(componentIds.insert(c->GetPrefabComponentId()).second,"Customization merged two components of the same type");
    Scene another;
    another.SetAssetManager(&assets);
    auto *copy =
        prefabs.Instantiate(another, custom.prefabGuid, nullptr, error);
    Check(copy != nullptr, error);
    Check(SettingBindingService::Get(*copy, speed.target, v, error) &&
              v.data.number == 3,
          "Guide binding failed after customization/new scene");
    AssetUsageIndex usage;
    usage.Refresh(assets, {{"unsaved-scene", "Unsaved Stage", edited, true}});
    const auto sourceScript =
        assets.FindGuidByPath((rootFolder / "Enemy.vscript").generic_string());
    auto uses = usage.Find(sourceScript);
    Check(std::any_of(uses.begin(), uses.end(),
                      [](const auto &u) {
                        return u.unsaved && u.path == "Unsaved Stage";
                      }),
          "Usage missed unsaved scene");
    // Three-way comparison and the save-time race check preserve external
    // changes.
    std::string baseline;
    const auto *event = assets.FindAsset(damageGuid);
    Check(VisualScriptAuthoring::ReadText(event->filePath, baseline, error),
          error);
    auto changed = Coauthor::Parse(baseline);
    changed.object["description"] = String("local edit");
    CoauthorAssetService::Review review;
    Check(CoauthorAssetService::ReviewSave(assets, damageGuid, baseline,
                                           Dump(changed), review, error),
          error);
    auto external = Coauthor::Parse(baseline);
    external.object["description"] = String("external edit");
    Check(VisualScriptAuthoring::WriteText(event->filePath, Dump(external),
                                           error),
          error);
    Check(!CoauthorAssetService::Save(assets, review, error),
          "Save-time conflict overwrote external file");
    Check(CoauthorAssetService::ReviewSave(assets, damageGuid, baseline,
                                           Dump(changed), review, error) &&
              review.conflict && !review.own.empty() &&
              !review.incoming.empty(),
          error);
    StarterPackageService::Plan clone;
    Check(StarterPackageService::Clone(assets, games[0].manifest,
                                       "Resources/ClonedGame", clone, error),
          error);
    Check(clone.project.startupSceneGuid != games[0].project.startupSceneGuid,
          "Starter reused scene GUID");
    Check(StarterPackageService::Apply(assets, clone, error), error);
    StarterPackageService::Plan collision;
    Check(!StarterPackageService::Clone(assets, games[0].manifest,
                                        "Resources/ClonedGame", collision,
                                        error),
          "Starter overwrote existing files");
    // Actual ImGui panels render the same guide, event definition and advanced
    // JSON.
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1800, 1600};
    io.DeltaTime = 1.f / 60;
    unsigned char *pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    Editor editor;
    editor.Initialize(&assets, &prefabs, nullptr, nullptr, -1, {}, {});
    CoauthorEditor ui;
    ui.Open(editor, damageGuid);
    for (int i = 0; i < 3; ++i) {
      ImGui::NewFrame();
      ImGui::SetNextWindowSize({600, 1200});
      ImGui::Begin("Guide Test");
      ui.Inspector(editor, scene, *a);
      ImGui::End();
      ui.Draw(editor, scene, false);
      ImGui::Render();
      Check(ImGui::GetDrawData()->TotalVtxCount > 0, "Guide UI drew nothing");
    }
    ui.Reset();
    ImGui::DestroyContext();
    std::cout << "PASS: two editable games, independent instances and test "
                 "world, follow/damage/death/reset, no edit writes, batch "
                 "Undo/Redo, requirement Undo, guided customization/reuse, "
                 "unsaved usage, three-way/save-time conflict, GUID "
                 "remapping/collision and ImGui guide/event panels\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
  }
}
