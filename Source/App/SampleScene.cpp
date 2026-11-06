#include "SampleScene.h"

#include "AssetManager.h"
#include "Graphics.h"
#include "InputManager.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "GameProject.h"
#include "SceneNavigator.h"
#include <filesystem>

namespace SampleScene {
namespace {

constexpr char kStartupScenePath[] =
    "Resources/Scenes/MainScene.json";

} // namespace

bool LoadStartup(
    Scene& scene,
    AssetManager& assetManager,
    Graphics& graphics,
    InputManager* inputManager,
    int defaultTextureHandle,
    const std::string& defaultTextureGuid,
    std::string& message) {
    SceneSerializer loader;
    loader.Initialize(
        &assetManager,
        &graphics,
        inputManager,
        defaultTextureHandle,
        defaultTextureGuid);
    if (!std::filesystem::exists("Resources/GameProject.json")) { return loader.Load(scene,kStartupScenePath,message); }
    GameProject project;
    if (!project.Load("Resources/GameProject.json",message) || !project.ValidateAssets(assetManager,message)) { return false; }
    const auto& guid=project.GetState().startupSceneGuid;
    if (!loader.Load(scene,assetManager.GetAssetPath(guid),message)) { return false; }
    auto navigation=std::make_shared<SceneNavigationState>(); navigation->project=project.GetState(); navigation->currentGuid=guid;
    for (const auto& id:project.GetState().sceneOrder) { navigation->paths[id]=assetManager.GetAssetPath(id); navigation->names[id]=id; }
    scene.GetGameSession()->SetSceneNavigation(std::move(navigation));
    return true;
}

void ResolveGameObjectIds(
    const Scene& scene,
    GameObjectIds& ids) {
    const auto findId = [&scene](const char* name) {
        if (const GameObject* object = scene.FindGameObject(name)) {
            return object->GetId();
        }
        return GameObject::Id{ 0 };
    };

    ids.triangles[0] = findId("Triangle 1");
    ids.triangles[1] = findId("Triangle 2");
    ids.model = findId("Cube Model");
    ids.skySphere = findId("Sky Sphere");
}

} // namespace SampleScene
