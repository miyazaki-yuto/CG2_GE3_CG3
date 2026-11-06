#include "AssetCustomizationService.h"
#include "AssetManager.h"
#include "BehaviorModel.h"
#include "CameraComponent.h"
#include "EditorHistory.h"
#include "GameObject.h"
#include "GameplayTemplates.h"
#include "Graphics.h"
#include "PlayerCameraRig.h"
#include "PrefabInstanceComponent.h"
#include "PrefabManager.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "TransformComponent.h"
#include "VisualScriptEditor.h"
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#include <crtdbg.h>
#include <filesystem>
#include <iostream>
using namespace VisualScriptJson;
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
using C = AssetCustomizationService;
void Check(bool ok, const std::string &text) {
    if (!ok)
        throw std::runtime_error(text);
}
std::string Read(const std::string &path) {
    std::string text, error;
    Check(VisualScriptAuthoring::ReadText(path, text, error), error);
    return text;
}
void UI(VisualScriptComponent &script) {
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1800, 1400};
    io.DeltaTime = 1.f / 60;
    unsigned char *pixels = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    VisualScriptEditor editor;
    const auto modified = script.GetGraph().ToJson();
    const auto draw = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({1700, 1300});
        editor.Draw(script.GetOwner());
        ImGui::Render();
    };
    draw();
    draw();
    auto *window = ImGui::FindWindowByName("ビジュアルスクリプト###Visual Script");
    Check(window != nullptr, "Visual Script window");
    ImGui::ActivateItemByID(window->GetID("###ResetCustomization"));
    draw();
    draw();
    Check(script.GetGraph().ToJson() != modified, "Real reset button did not restore source graph");
    ImGui::FocusWindow(window);
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_Z, true);
    draw();
    io.AddKeyEvent(ImGuiKey_Z, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    draw();
    Check(script.GetGraph().ToJson() == modified, "Reset was not one Undo");
    ImGui::ActivateItemByID(window->GetID("###SaveCustomization"));
    draw();
    Check(editor.TakeCustomizationSaveRequest(), "Real save button did not request export");
    ImGui::DestroyContext();
}
int main() {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    try {
        std::string error;
        Graphics graphics;
        AssetManager assets;
        Check(assets.Initialize(&graphics, "Resources"), "Asset registry");
        SceneSerializer serializer;
        serializer.Initialize(&assets, nullptr, nullptr, -1, {});
        PrefabManager prefabs;
        prefabs.Initialize(&assets, nullptr, nullptr);
        Scene scene;
        scene.SetAssetManager(&assets);
        auto *player = scene.CreateGameObjectWithId(10, "Player");
        auto *camera = scene.CreateGameObjectWithId(20, "Player Camera");
        camera->SetParent(player, false);
        camera->AddComponent<CameraComponent>(nullptr, nullptr, nullptr);
        auto *target = scene.CreateGameObjectWithId(30, "Hit Visual");
        target->SetParent(player, false);
        auto *outside = scene.CreateGameObjectWithId(90, "Scene Target");
        auto *script = player->AddComponent<VisualScriptComponent>();
        script->SetAssetManager(&assets);
        auto &graph = script->GetGraph();
        graph.Clear();
        int call = 0;
        Check(Behaviors::AddPreset(graph, 1, call, error), error);
        const auto bodyId = graph.FindNode(call)->behaviorId;
        auto &wrapper = graph.AddBehavior("Nested target", false);
        const auto wrapperId = wrapper.id;
        wrapper.defaultCondition = 4;
        const int inner = wrapper.graph.AddBehaviorCall(*graph.FindBehavior(bodyId)).id;
        wrapper.graph.FindNode(inner)->behaviorOverrides["target"] = Number(30);
        Check(wrapper.graph.Connect(1, 0, inner, 0), "Nested target execution");
        graph.FindNode(call)->behaviorId = wrapperId;
        graph.FindNode(call)->behaviorOverrides.clear();
        graph.RefreshBehaviorSignatures();

        auto &speed = graph.AddVariable(T::Float);
        speed.name = "Speed";
        speed.floatValue = 5;
        speed.metadata.exposed = true;
        auto &reference = graph.AddVariable(T::GameObject);
        reference.name = "External";
        reference.metadata.exposed = true;
        const auto refId = reference.id;
        script->GetObjectReferences()["External"] = outside->GetId();
        Check(graph.Save("Resources/Original.vscript", error), error);
        const auto originalGuid = assets.ImportVisualScript("Resources/Original.vscript", &error);
        Check(!originalGuid.empty(), error);
        auto state = script->CaptureAuthoringState();
        state.path = "Resources/Original.vscript";
        state.guid = originalGuid;
        state.savedGraphJson = graph.ToJson();
        state.baselineFileText = Read(state.path);
        state.baselineKnown = state.baselineExists = true;
        Check(script->RestoreAuthoringState(state), script->GetLastError());
        const auto source = Read(state.path), sourceMeta = Read(state.path + ".meta");
        auto &other = scene.CreateGameObject("Other");
        auto *otherScript = other.AddComponent<VisualScriptComponent>();
        otherScript->SetAssetManager(&assets);
        otherScript->SetScriptPath(state.path);
        Check(otherScript->LoadGraph(), otherScript->GetLastError());

        graph.FindVariable("Speed")->floatValue = 6;
        std::string dirtySnapshot;
        Check(serializer.SerializeToString(scene, dirtySnapshot, error), error);
        Scene dirtyScene;
        dirtyScene.SetAssetManager(&assets);
        Check(serializer.DeserializeFromString(dirtyScene, dirtySnapshot, error, false), error);
        auto *dirtyScript = dirtyScene.FindGameObject(10)->GetComponent<VisualScriptComponent>();
        Check(dirtyScript->GetGraph().FindVariable("Speed")->floatValue == 6 &&
                  dirtyScript->IsGraphDirty(),
              "Unsaved external graph was lost in scene snapshot");
        graph.FindVariable("Speed")->floatValue = 5;
        Check(C::Begin(*script, error), error);
        Check(script->GetScriptPath().empty() && !script->CustomizationJson().empty(),
              "Fork did not detach shared script");
        graph.FindVariable("Speed")->floatValue = 8;
        Check(!C::Differences(*script).empty(), "Source comparison empty");
        Check(otherScript->GetGraph().FindVariable("Speed")->floatValue == 5 &&
                  Read(state.path) == source,
              "Fork changed shared script");
        std::cout << "PASS fork/UI begin\n";
        UI(*script);
        // Published internal settings survive persistence and keep immutable IDs.
        auto *definition = graph.FindBehavior(bodyId);
        int delay = 0;
        for (const auto &node : definition->graph.GetNodes())
            if (node.type == N::Delay)
                delay = node.id;
        VisualScriptVariableMetadata metadata;
        metadata.hasRange = true;
        metadata.minimum = 0;
        metadata.maximum = 5;
        metadata.step = .1f;
        metadata.description = "時間";
        Check(C::Publish(graph, bodyId, delay, "Duration", "長さの調整", error, metadata), error);
        Check(graph.FindBehavior(bodyId)->parameters.back().name == "長さの調整",
              "Setting was not published");
        std::cout << "PASS publish\n";
        std::string before;
        Check(serializer.SerializeToString(scene, before, error), error);
        Scene restored;
        restored.SetAssetManager(&assets);
        Check(serializer.DeserializeFromString(restored, before, error, false), error);
        Check(!restored.FindGameObject(10)
                   ->GetComponent<VisualScriptComponent>()
                   ->CustomizationJson()
                   .empty(),
              "Fork metadata lost on scene reload");
        std::cout << "PASS scene roundtrip\n";
        C::Options options;
        options.name = "StaminaPlayer";
        options.folder = "Resources/MyAssets";
        options.hierarchy = true;
        options.switchInstance = true;
        C::Plan plan;
        Check(C::Preview(*player, assets, serializer, options, plan, error), error);
        Check(!std::filesystem::exists("Resources/MyAssets"), "Preview wrote files");
        Check(!plan.warnings.empty(), "External reference was silently retained");
        std::cout << "PASS preview\n";
        const auto planned = plan;
        graph.FindVariable("Speed")->floatValue = 9;
        Check(!C::Commit(*player, assets, serializer, &prefabs, plan, error) &&
                  !std::filesystem::exists("Resources/MyAssets"),
              "Stale preview committed");
        graph.FindVariable("Speed")->floatValue = 8;
        Check(C::Preview(*player, assets, serializer, options, plan, error), error);
        const auto savedGuid = plan.prefabGuid;
        Check(C::Commit(*player, assets, serializer, &prefabs, plan, error), error);
        std::cout << "PASS commit\n";
        Check(player->GetId() == 10 && script->GetScriptGuid() != originalGuid &&
                  player->GetComponent<PrefabInstanceComponent>()->GetPrefabGuid() == savedGuid,
              "Saved asset did not relink existing instance");
        Check(Read("Resources/Original.vscript") == source &&
                  Read("Resources/Original.vscript.meta") == sourceMeta,
              "Original asset or metadata changed");
        Scene destination;
        destination.SetAssetManager(&assets);
        destination.CreateGameObjectWithId(1000, "Occupied IDs");
        auto *instance = prefabs.Instantiate(destination, savedGuid, nullptr, error);
        Check(instance != nullptr, error);
        auto *loaded = instance->GetComponent<VisualScriptComponent>();
        Check(loaded && loaded->GetGraph().FindVariable("Speed")->floatValue == 8,
              "Modified graph not reusable");
        uint64_t hit = 0;
        for (auto *child : instance->GetChildren())
            if (child->GetName() == "Hit Visual")
                hit = child->GetId();
        Check(hit && hit != 30, "Prefab did not remap IDs");
        bool localRef = false;
        for (const auto &[name, value] : loaded->ResolveInitialValues()) {
            (void)name;
            if (value.type == T::GameObject && value.objectId == hit)
                localRef = true;
        }
        Check(localRef, "Exported graph reference did not follow the prefab child");
        Check(loaded->ResolveInitialValues().at("External").objectId == 0,
              "External reference leaked into new scene");
        for (const auto &node : loaded->GetGraph().GetNodes())
            if (node.type == N::RunBehavior)
                Check(!node.behaviorOverrides.contains("target"),
                      "Graph retained a scene-specific object ID");
        // Scene Undo changes the binding; created assets deliberately remain reusable.
        std::string after;
        Check(serializer.SerializeToString(scene, after, error), error);
        EditorHistory history;
        history.Initialize(&serializer);
        history.CommitSnapshots("Save customization", before, after, 10);
        uint64_t selected = 10;
        Check(history.Undo(scene, selected, error), error);
        Check(std::filesystem::exists(assets.GetAssetPath(savedGuid)), "Undo deleted saved asset");
        Check(history.Redo(scene, selected, error), error);
        player = scene.FindGameObject(10);
        script = player->GetComponent<VisualScriptComponent>();
        Check(!C::Preview(*player, assets, serializer, options, plan, error),
              "Existing output was overwritten");
        options.name = "OnlyLogic";
        options.hierarchy = false;
        options.scriptObject = 10;
        options.switchInstance = false;
        Check(C::Preview(*player, assets, serializer, options, plan, error), error);
        const auto unchanged = script->GetScriptGuid();
        Check(C::Commit(*player, assets, serializer, &prefabs, plan, error) &&
                  script->GetScriptGuid() == unchanged,
              "Save without switching changed instance");
        options.name = "Conflict";
        Check(C::Preview(*player, assets, serializer, options, plan, error), error);
        Check(VisualScriptAuthoring::WriteText(script->GetScriptPath(),
                                               Read(script->GetScriptPath()) + "\n", error),
              error);
        Check(!C::Commit(*player, assets, serializer, &prefabs, plan, error) &&
                  !std::filesystem::exists("Resources/MyAssets/Conflict.vscript"),
              "Source file conflict was ignored");
        // The engine's actual 3D mouse-view template remains an editable, portable prefab.
        GameplayTemplates::Options templateOptions;
        templateOptions.kind = PlayerControls::Kind::FirstPerson3D;
        templateOptions.name = "Standard3D";
        GameplayTemplates::ApplyKindDefaults(templateOptions);
        AssetFileOperations::Plan templateFiles;
        Check(GameplayTemplates::Preview(assets, "Resources/Templates", templateOptions,
                                         templateFiles, error) &&
                  AssetFileOperations::Apply(templateFiles, assets, error),
              error);
        auto *standard = prefabs.Instantiate(scene, templateFiles.guid, nullptr, error);
        Check(standard != nullptr, error);
        auto *standardScript = standard->GetComponent<VisualScriptComponent>();
        Check(C::Begin(*standardScript, error), error);
        auto &stamina = standardScript->GetGraph().AddVariable(T::Float);
        stamina.name = "Stamina";
        stamina.floatValue = 100;
        stamina.metadata.exposed = true;
        C::Options custom3D;
        custom3D.name = "Custom3D";
        custom3D.folder = "Resources/MyAssets";
        C::Plan customPlan;
        Check(C::Preview(*standard, assets, serializer, custom3D, customPlan, error), error);
        const auto customGuid = customPlan.prefabGuid;
        Check(C::Commit(*standard, assets, serializer, &prefabs, customPlan, error), error);
        auto *threeD = prefabs.Instantiate(destination, customGuid, nullptr, error);
        Check(threeD &&
                  threeD->GetComponent<VisualScriptComponent>()->GetGraph().FindVariable("Stamina"),
              "Modified standard template could not be reused");
        auto *rig = threeD->GetComponent<PlayerCameraRig>();
        Check(rig && rig->targetId == threeD->GetId() &&
                  destination.FindGameObject(rig->cameraId) &&
                  destination.FindGameObject(rig->cameraId)->GetParent() == threeD,
              "Template camera rig references were not portable");
        scene.SetRuntimeUpdateEnabled(true);
        Check(!C::Begin(*script, error) &&
                  !C::Preview(*player, assets, serializer, options, plan, error),
              "Runtime edit lock bypassed");
        std::cout << "PASS: fork isolation, real ImGui reset/Undo/save, publication, persistence, "
                     "no-write preview, atomic conflict rejection, prefab/script/meta export, "
                     "original preservation, cross-scene child remap, external reference clearing, "
                     "relink and Undo/Redo\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
