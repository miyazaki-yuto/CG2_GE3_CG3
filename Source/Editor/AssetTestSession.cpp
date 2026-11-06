#include "AssetTestSession.h"
#include "AssetGuideComponent.h"
#include "AssetManager.h"
#include "CameraComponent.h"
#include "ColliderComponent.h"
#include "Graphics.h"
#include "PrefabManager.h"
#include "PrimitiveRendererComponent.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "SettingBindingService.h"
#include "TransformComponent.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptComponent.h"
#include <algorithm>
#include <cmath>
using namespace VisualScriptJson;
AssetTestSession::AssetTestSession() = default;
AssetTestSession::~AssetTestSession() { Stop(); }
void AssetTestSession::Stop() {
  if (scene_)
    scene_->Clear();
  scene_.reset();
  prefabs_.reset();
  subject_ = target_ = 0;
  paused_ = true;
}
GameObject *AssetTestSession::Subject() const {
  return scene_ ? scene_->FindGameObject(subject_) : nullptr;
}
GameObject *AssetTestSession::Target() const {
  return scene_ ? scene_->FindGameObject(target_) : nullptr;
}
bool AssetTestSession::Open(GameObject &root, const Coauthor::Guide &guide,
                            std::string &error) {
  if (!root.GetScene() || root.GetScene()->IsRuntimeUpdateEnabled() ||
      root.GetScene()->HasPendingDebugFrame()) {
    error = "編集モードでテストを開始してください。";
    return false;
  }
  Stop();
  assets_ = root.GetScene()->GetAssetManager();
  graphics_ = assets_ ? assets_->GetGraphics() : nullptr;
  if (graphics_ && !graphics_->GetTextureManager())
    graphics_ = nullptr;
  guide_ = guide;
  source_ = root.GetId();
  audio_ = root.GetScene()->GetAudioManager();
  serializer_ = std::make_unique<SceneSerializer>();
  serializer_->Initialize(
      assets_, graphics_, nullptr,
      graphics_ ? graphics_->LoadTexture("Resources/White.png") : -1, {});
  serializer_->SetSimulationSandbox(true);
  environment_.clear();
  environmentRoot_ = 0;
  if (!serializer_->SerializeHierarchyToString(*root.GetScene(), root,
                                               snapshot_, error, false))
    return false;
  try {
    auto json = Coauthor::Parse(snapshot_);
    restrictions_.clear();
    for (auto &object : json.object.at("gameObjects").array) {
      auto &components = object.object.at("components").array;
      for (auto &component : components)
        if (Coauthor::Text(component, "type") == "VisualScript") {
          auto *original = root.GetScene()->FindGameObject(
              static_cast<uint64_t>(object.object.at("id").number));
          if (auto *script =
                  original ? original->GetComponent<VisualScriptComponent>()
                           : nullptr)
            component.object["graphJson"] = String(script->GetGraph().ToJson());
        }
      std::erase_if(components, [&](const auto &c) {
        const auto type = Coauthor::Text(c, "type");
        const bool skip = type == "Light" || type == "NativeScript" ||
                          type == "PrefabInstance";
        if (skip)
          restrictions_.push_back(Coauthor::Text(object, "name") + ": " + type +
                                  " は独立テスト対象外です。");
        return skip;
      });
    }
    snapshot_ = Dump(json);
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
  restrictions_.push_back(
      "セーブ・ロード、シーン変更、共有データの更新は実行しません。Light・Nativ"
      "eScriptは生成したPrefabでもテスト対象外です。");
  try {
    const auto environment =
        Coauthor::Text(guide_.test, "environmentPrefabGuid");
    if (!environment.empty()) {
      const auto *asset = assets_ ? assets_->FindAsset(environment) : nullptr;
      if (!asset || asset->type != AssetType::Prefab) {
        error = "テスト環境のPrefabがありません。";
        return false;
      }
      if (!VisualScriptAuthoring::ReadText(asset->filePath, environment_,
                                           error))
        return false;
      auto json = Coauthor::Parse(environment_);
      for (const auto &o : json.object.at("gameObjects").array)
        if (o.object.at("parentId").type == JsonValue::Type::Null) {
          if (environmentRoot_) {
            error = "テスト環境のルートは1つにしてください。";
            return false;
          }
          environmentRoot_ = static_cast<uint64_t>(o.object.at("id").number);
        }
      if (!environmentRoot_) {
        error = "テスト環境のルートがありません。";
        return false;
      }
    }
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
  return Reset(error);
}
bool AssetTestSession::Reset(std::string &error) {
  Stop();
  if (snapshot_.empty()) {
    error = "テストの開始状態がありません。";
    return false;
  }
  Scene staged;
  staged.SetAssetManager(assets_);
  if (!serializer_->DeserializeFromString(staged, snapshot_, error, false))
    return false;
  scene_ = std::make_unique<Scene>("Asset Test");
  scene_->SetAssetManager(assets_);
  scene_->SetGameSession(std::make_shared<GameSession>());
  scene_->SetMediaServices(audio_,
                           graphics_ ? graphics_->GetShaderManager() : nullptr);
  // The dummy is created before remapping; an old external ID can never resolve
  // accidentally.
  auto &target = scene_->CreateGameObject("Test Player");
  target_ = target.GetId();
  target.SetTag("Player");
  target.GetTransform().SetPosition(
      {Coauthor::Number(guide_.test, "targetX", 3),
       Coauthor::Number(guide_.test, "targetY", 1),
       Coauthor::Number(guide_.test, "targetZ", 0)});
  if (auto *root = scene_->AppendHierarchy(std::move(staged), source_))
    subject_ = root->GetId();
  else {
    error = "テスト対象を複製できません。";
    Stop();
    return false;
  }
  const auto primitive = [&](GameObject &o) {
    if (graphics_)
      o.AddComponent<PrimitiveRendererComponent>(
          graphics_->GetPrimitiveDrawer(),
          PrimitiveRendererComponent::PrimitiveType::Sphere,
          graphics_->LoadTexture("Resources/White.png"));
  };
  primitive(target);
  if (!environment_.empty()) {
    Scene fixtures;
    if (!serializer_->DeserializeFromString(fixtures, environment_, error,
                                            false) ||
        !scene_->AppendHierarchy(std::move(fixtures), environmentRoot_)) {
      Stop();
      return false;
    }
  }
  auto &floor = scene_->CreateGameObject("Test Floor");
  floor.GetTransform().SetPosition({0, -.5f, 0});
  auto *collider = floor.AddComponent<ColliderComponent>(
      nullptr, -1, ColliderComponent::ColliderType::Aabb);
  collider->SetHalfExtents({20, .5f, 20});
  floor.AddComponent<RigidbodyComponent>()->SetBodyType(
      RigidbodyComponent::BodyType::Static);
  if (graphics_) {
    const Vector3 corners[] = {
        {-20, .5f, -20}, {-20, .5f, 20}, {20, .5f, 20}, {20, .5f, -20}};
    for (const auto indices :
         {std::array<int, 3>{0, 1, 2}, std::array<int, 3>{0, 2, 3}}) {
      PrimitiveRendererComponent::TriangleVertices vertices{};
      for (size_t i = 0; i < 3; ++i) {
        auto v = corners[indices[i]];
        vertices[i] = {{v.x, v.y, v.z, 1}, {0, 0}, {0, 1, 0}};
      }
      auto *visual = floor.AddComponent<PrimitiveRendererComponent>(
          graphics_->GetPrimitiveDrawer(),
          PrimitiveRendererComponent::PrimitiveType::Triangle,
          graphics_->LoadTexture("Resources/White.png"));
      visual->SetTriangleVertices(vertices);
      visual->SetLightingEnabled(false);
      visual->SetColor({.16f, .2f, .24f, 1});
    }
  }

  auto &wall = scene_->CreateGameObject("Test Obstacle");
  wall.GetTransform().SetPosition({2, .5f, 3});
  wall.AddComponent<ColliderComponent>(nullptr, -1,
                                       ColliderComponent::ColliderType::Aabb)
      ->SetHalfExtents({1, .5f, 1});
  scene_->CreateGameObject("Test Camera")
      .AddComponent<CameraComponent>(nullptr, nullptr, nullptr);
  prefabs_ = std::make_unique<PrefabManager>();
  prefabs_->Initialize(assets_, graphics_, nullptr);
  prefabs_->Serializer().SetSimulationSandbox(true);
  scene_->SetPrefabManager(prefabs_.get());
  // Unresolved external public targets are deliberately rebound to the test
  // participant only.
  for (const auto &f : guide_.fields)
    if (f.target.type == "GameObject" && f.target.kind == "variable") {
      SettingBindingService::Value v;
      std::string ignored;
      if (SettingBindingService::Get(*Subject(), f.target, v, ignored) &&
          v.data.type == JsonValue::Type::Null) {
        SettingBindingService::Plan p;
        if (SettingBindingService::Preview(
                *Subject(),
                {{f, VisualScriptParameters::ValueJson(
                         VisualScriptParameterValue::Object(target_))}},
                p, ignored))
          SettingBindingService::Apply(*Subject(), p, ignored);
      }
    }
  scene_->EnableIsolatedSimulation();
  scene_->SetRuntimeUpdateEnabled(true);
  paused_ = true;
  error.clear();
  return true;
}
bool AssetTestSession::Step(float dt, std::string &error) {
  if (!scene_ || !std::isfinite(dt) || dt < 0 || dt > .1f) {
    error = "テストの更新時間は0〜0.1秒にしてください。";
    return false;
  }
  scene_->UpdateIsolated(dt);
  for (const auto &o : scene_->GetGameObjects())
    if (auto *s = o->GetComponent<VisualScriptComponent>();
        s && !s->GetLastError().empty()) {
      error = s->GetLastError();
      paused_ = true;
      return false;
    }
  error.clear();
  return true;
}
void AssetTestSession::Pause(bool pause) {
  paused_ = pause;
  if (scene_)
    for (const auto &o : scene_->GetGameObjects())
      if (auto *script = o->GetComponent<VisualScriptComponent>())
        script->PauseOwnedAudio(pause);
}
