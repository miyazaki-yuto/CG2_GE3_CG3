#include "AssetManager.h"
#include "GameObject.h"
#include "Graphics.h"
#include "PlayerControlsGraph.h"
#include "PrefabInstanceComponent.h"
#include "PrefabManager.h"
#include "PrefabOverrideService.h"
#include "Scene.h"
#include "SceneDocumentManager.h"
#include "SceneSerializer.h"
#include "TeamWorkspace.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptComponent.h"
#include <chrono>
#include <crtdbg.h>
#include <iostream>
#include <thread>

using namespace VisualScriptJson;
void Check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}
std::string Snapshot(Scene& scene, SceneSerializer& serializer) {
    std::string text, error;
    Check(serializer.SerializeToString(scene, text, error), error);
    return TeamWorkspace::SharedDocument(text);
}
void Write(const std::string& path, const std::string& text) {
    std::string error;
    Check(VisualScriptAuthoring::WriteText(path, text, error), error);
}
int main() {
    std::cout.setf(std::ios::unitbuf);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    try {
        std::string error;
        Graphics graphics;
        AssetManager assets;
        Check(assets.Initialize(&graphics, "Resources"), assets.GetLastError());
        PrefabManager prefabs;
        prefabs.Initialize(&assets, nullptr, nullptr);
        SceneSerializer serializer;
        serializer.Initialize(&assets, nullptr, nullptr, -1, {});
        Scene source("Legacy Player");
        source.CreateGameObject("Player").SetPrefabObjectId("player");
        JsonValue legacy;
        Check(JsonParser(Snapshot(source, serializer)).Parse(legacy, error), error);
        auto native = Object();
        native.object = {{"type", String("NativeScript")},
                         {"prefabComponentId", String("controller")},
                         {"enabled", Boolean(true)},
                         {"scriptType", String("Builtin.Controls.FirstPerson3D")},
                         {"propertiesJson", String("{}")}};
        legacy.object.at("gameObjects").array.front().object.at("components").array.push_back(native);
        const auto original = Dump(legacy);
        auto first = original, second = original;
        Check(PlayerControlsGraph::MigrateSceneJson(first, error) &&
                  PlayerControlsGraph::MigrateSceneJson(second, error), error);
        Check(first == second, "Legacy controller migration generated unstable node identities");
        auto migrated = first;
        Check(PlayerControlsGraph::MigrateSceneJson(migrated, error) && migrated == first,
              "Migration replaced an authored graph");
        PrefabOverrideService::Json a, b;
        Check(PrefabOverrideService::Normalize(original, "sample", a, error) &&
                  PrefabOverrideService::Normalize(original, "sample", b, error), error);
        Check(Dump(a) == Dump(b), "Reading the same prefab changed its baseline");
        std::cout << "PASS deterministic legacy migration and prefab normalization\n";

        Write("Resources/Player.prefab", original);
        const auto prefabGuid = assets.ImportPrefab("Resources/Player.prefab", &error);
        Check(!prefabGuid.empty(), error);
        Scene placed;
        placed.SetAssetManager(&assets);
        placed.SetPrefabManager(&prefabs);
        auto* player = prefabs.Instantiate(placed, prefabGuid, nullptr, error);
        Check(player != nullptr, error);
        const auto playerId = player->GetId();
        auto* tracking = player->GetComponent<PrefabInstanceComponent>();
        // Older saved baselines contain the random IDs produced by the old migration.
        // Source bytes/revision are unchanged, so loading must retain that saved baseline.
        JsonValue oldBaseline;
        Check(JsonParser(tracking->GetBaselineJson()).Parse(oldBaseline, error), error);
        auto& graphText = oldBaseline.object.at("objects").object.at("player")
                              .object.at("components").object.at("controller")
                              .object.at("graphJson").string;
        JsonValue oldGraph;
        Check(JsonParser(graphText).Parse(oldGraph, error), error);
        for (auto& node : oldGraph.object.at("nodes").array)
            node.object.at("authoringId") = String("old-" + std::to_string(static_cast<int>(node.Find("id")->number)));
        graphText = Dump(oldGraph);
        tracking->SetTracking(Dump(oldBaseline), tracking->GetOverridesJson(), tracking->GetSourceRevision());
        Write("Resources/Main.json", Snapshot(placed, serializer));
        const auto sceneGuid = assets.ImportScene("Resources/Main.json", &error);
        Check(!sceneGuid.empty(), error);

        Scene edit;
        Check(serializer.Load(edit, "Resources/Main.json", error), error);
        edit.SetAssetManager(&assets);
        edit.SetPrefabManager(&prefabs);
        SceneDocumentManager documents;
        documents.Initialize(&serializer, &assets, nullptr, nullptr);
        Check(documents.Adopt(edit, sceneGuid, error), error);
        const auto before = Snapshot(edit, serializer);
        auto* untouched = edit.FindGameObject(playerId);
        Check(!documents.IsDirty(sceneGuid), "Loaded scene starts dirty");
        std::this_thread::sleep_for(std::chrono::milliseconds(550));
        prefabs.Update(edit);
        Check(documents.Capture(edit, error), error);
        Check(edit.FindGameObject(playerId) == untouched && Snapshot(edit, serializer) == before &&
                  !documents.IsDirty(sceneGuid), "Initial prefab poll changed a saved scene");
        Check(untouched->GetComponent<PrefabInstanceComponent>()->IsRuntimeSynchronized(),
              "Unchanged prefab was not acknowledged");
        Check(prefabs.SynchronizeScene(edit, error) && Snapshot(edit, serializer) == before, error);

        Scene other("Other");
        Write("Resources/Other.json", Snapshot(other, serializer));
        const auto otherGuid = assets.ImportScene("Resources/Other.json", &error);
        Check(!otherGuid.empty() && documents.Activate(edit, otherGuid, error) &&
                  documents.Activate(edit, sceneGuid, error), error);
        Check(!documents.IsDirty(sceneGuid) && Snapshot(edit, serializer) == before,
              "Switching back to a saved scene marked it dirty");
        std::cout << "PASS unchanged startup poll and scene switching preserve saved baselines\n";

        auto* current = edit.FindGameObject(playerId);
        current->GetTransform().GetLocalTransform().translate.x = 4;
        Check(documents.Capture(edit, error) && documents.IsDirty(sceneGuid),
              "Real transform edit did not mark the scene dirty");
        Check(documents.Save(sceneGuid, error), error);
        Scene reopened;
        Check(serializer.Load(reopened, "Resources/Main.json", error), error);
        reopened.SetPrefabManager(&prefabs);
        const auto saved = Snapshot(reopened, serializer);
        Check(prefabs.SynchronizeScene(reopened, error) && Snapshot(reopened, serializer) == saved,
              "Saved edit changes again after reopening");
        Check(reopened.FindGameObject(playerId)->GetTransform().GetWorldPosition().x == 4,
              "Reopening lost the instance position");

        // Actual source changes must still apply and make the scene dirty.
        legacy.object.at("gameObjects").array.front().object.at("tag") = String("Updated");
        Write("Resources/Player.prefab", Dump(legacy));
        std::this_thread::sleep_for(std::chrono::milliseconds(550));
        prefabs.Update(edit);
        Check(documents.Capture(edit, error) && documents.IsDirty(sceneGuid),
              "External prefab change was hidden");
        current = edit.FindGameObject(playerId);
        Check(current->GetTag() == "Updated" && current->GetTransform().GetWorldPosition().x == 4,
              "Source update failed or overwrote the instance edit");
        std::cout << "PASS real edits, save/reopen and external prefab updates preserve overrides\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
