#include "NodeControlTemplates.h"
#include "AssetGuideComponent.h"
#include "VisualScriptParameters.h"
#include "PlayerControlsGraph.h"
#include "GameplayTemplates.h"
#include "AssetCatalog.h"
#include "EngineAPI.h"
#include "CameraComponent.h"
#include "SceneSerializer.h"
#include <cmath>
#include <stdexcept>
namespace GameplayTemplates {
void ApplyKindDefaults(Options& o) {
    o.configuredKind = o.kind;
    o.motor = {};
    o.camera = {};
    o.speed = 5;
    o.jumpSpeed = 6;
    o.mouseSensitivity = .0025f;
    const int k = static_cast<int>(o.kind);
    o.motor.plane = k < 2 ? 0 : 1;
    o.motor.horizontalOnly = k == 1;
    o.motor.jumpEnabled = k != 0;
    o.motor.reference = k >= 2 ? 1 : 0;
    o.camera.mode = k;
    o.camera.distance = k < 2 ? 18 : 7.28f;
    o.camera.lockPointer = k == 3;
    o.camera.lookAhead = k == 3 ? 0 : .15f;
}
namespace {
Options Resolve(const Options& source) {
    if (source.kind == source.configuredKind)
        return source;
    Options result = source, baseline;
    ApplyKindDefaults(result);
    for (const auto& f : CharacterMotorSettings::Floats())
        if (source.motor.*f.member != baseline.motor.*f.member)
            result.motor.*f.member = source.motor.*f.member;
    for (const auto& f : CharacterMotorSettings::Bools())
        if (source.motor.*f.member != baseline.motor.*f.member)
            result.motor.*f.member = source.motor.*f.member;
    for (const auto& f : PlayerCameraSettings::Floats())
        if (source.camera.*f.member != baseline.camera.*f.member)
            result.camera.*f.member = source.camera.*f.member;
    for (const auto& f : PlayerCameraSettings::Bools())
        if (source.camera.*f.member != baseline.camera.*f.member)
            result.camera.*f.member = source.camera.*f.member;
    if (source.motor.plane != baseline.motor.plane)
        result.motor.plane = source.motor.plane;
    if (source.motor.reference != baseline.motor.reference)
        result.motor.reference = source.motor.reference;
    result.motor.extraJumps = source.motor.extraJumps;
    return result;
}
void Quad(GameObject& object, const Vector3& a, const Vector3& b, const Vector3& c,
          const Vector3& d, const Vector4& color, const std::string& texture = {}) {
    const Vector3 corners[] = {a, b, c, d};
    const Vector2 uv[] = {{0, 1}, {0, 0}, {1, 0}, {1, 1}};
    for (const auto indices : {std::array<int, 3>{0, 1, 2}, std::array<int, 3>{0, 2, 3}}) {
        PrimitiveRendererComponent::TriangleVertices vertices{};
        for (size_t i = 0; i < 3; ++i) {
            const auto v = corners[indices[i]];
            vertices[i] = {{v.x, v.y, v.z, 1}, uv[indices[i]], {0, 0, -1}};
        }
        auto* renderer = object.AddComponent<PrimitiveRendererComponent>(
            nullptr, PrimitiveRendererComponent::PrimitiveType::Triangle, -1, texture);
        renderer->SetTriangleVertices(vertices);
        renderer->SetColor(color);
        renderer->SetLightingEnabled(false);
    }
}
void Floor(Scene& scene, int kind) {
    auto& floor = scene.CreateGameObject("Test Floor");
    floor.SetTag("Ground");
    if (kind == 0) {
        floor.GetTransform().SetLocalPosition({0, 0, 1});
        Quad(floor, {-8, -6, 0}, {-8, 6, 0}, {8, 6, 0}, {8, -6, 0}, {.12f, .15f, .18f, 1});
        for (int i = 0; i < 4; ++i) {
            auto& wall = scene.CreateGameObject("Boundary " + std::to_string(i));
            wall.GetTransform().SetLocalPosition(i < 2 ? Vector3{i == 0 ? -8.f : 8.f, 0, 0}
                                                       : Vector3{0, i == 2 ? -6.f : 6.f, 0});
            auto* c = wall.AddComponent<ColliderComponent>(nullptr, -1,
                                                           ColliderComponent::ColliderType::Aabb);
            c->SetHalfExtents(i < 2 ? Vector3{.5f, 6, .5f} : Vector3{8, .5f, .5f});
            c->SetDebugDrawEnabled(false);
        }
        return;
    }
    floor.GetTransform().SetLocalPosition({0, -.5f, 0});
    auto* c =
        floor.AddComponent<ColliderComponent>(nullptr, -1, ColliderComponent::ColliderType::Aabb);
    c->SetHalfExtents({12, .5f, kind == 1 ? 1.f : 12.f});
    c->SetDebugDrawEnabled(false);
    if (kind == 1)
        Quad(floor, {-12, -.5f, .1f}, {-12, .5f, .1f}, {12, .5f, .1f}, {12, -.5f, .1f},
             {.25f, .28f, .32f, 1});
    else
        Quad(floor, {-12, .5f, -12}, {-12, .5f, 12}, {12, .5f, 12}, {12, .5f, -12},
             {.25f, .28f, .32f, 1});
}
bool Build(AssetManager& assets, const std::string& folder, const Options& sourceOptions, bool test,
           AssetFileOperations::Plan& plan, std::string& error) {
    plan = {};
    try {
        const auto options = Resolve(sourceOptions);
        if (!std::isfinite(options.capsuleRadius) || !std::isfinite(options.capsuleHeight) ||
            options.capsuleRadius <= 0 || options.capsuleHeight < 2 * options.capsuleRadius) {
            error = "カプセルの半径・全高が不正です。";
            return false;
        }
        const auto& name = options.name;
        if (name.empty() || name.size() > 100 || name == "." || name == ".." ||
            name.find_first_of("<>:\"/\\|?*\r\n\t") != std::string::npos || name.back() == '.' ||
            name.back() == ' ')
            throw std::runtime_error("名前にはファイル名として使える文字を指定してください。");
        for (const auto ch : name)
            if (static_cast<unsigned char>(ch) < 32)
                throw std::runtime_error("名前に制御文字は使えません。");
        const int kind = static_cast<int>(options.kind);
        if (kind < 0 || kind > 3)
            throw std::runtime_error("操作テンプレートの種類が不正です。");
        auto motorSettings = options.motor;

        if (options.speed != 5)
            motorSettings.speed = options.speed;
        if (options.jumpSpeed != 6)
            motorSettings.jumpSpeed = options.jumpSpeed;
        auto cameraSettings = options.camera;
        if (options.mouseSensitivity != .0025f)
            cameraSettings.sensitivity = options.mouseSensitivity;
        if(motorSettings.plane!=(kind<2?0:1)||cameraSettings.mode!=kind){error="移動平面とカメラ種類はテンプレートの種類に合わせてください。独自の組み合わせは内部グラフで編集できます。";return false;}
        if (!motorSettings.Validate(error) || !cameraSettings.Validate(error))
            return false;
        if (!std::isfinite(options.modelScale) || options.modelScale <= 0 ||
            options.modelScale > 100)
            throw std::runtime_error("モデル倍率は0より大きく100以下にしてください。");
        for (const auto& [guid, type] : {std::pair{options.modelGuid, AssetType::Model},
                                         std::pair{options.textureGuid, AssetType::Texture}})
            if (!guid.empty()) {
                const auto* asset = assets.FindAsset(guid);
                if (!asset || asset->type != type)
                    throw std::runtime_error(
                        "見た目に指定したアセットが見つからないか、種類が違います。");
            }
        Scene scene(test ? name + " Test" : name);
        auto& player = scene.CreateGameObject(name);
        player.SetTag("Player");
        auto* motor = player.AddComponent<CharacterMotorComponent>();
        motor->settings = motorSettings;
        motor->graphDriven = true;
        auto* script=player.AddComponent<VisualScriptComponent>();
        if(!NodeControlTemplates::Load(assets,kind,script->GetGraph(),error))return false;
        NodeControlTemplates::Settings(script->GetGraph(),motorSettings,cameraSettings,options.includeCamera||test);
        std::vector<std::pair<std::string,std::string>> files;
        std::map<std::string,std::string> guids;
        const auto scriptsPath=AssetPaths::Text(AssetPaths::From(folder)/AssetPaths::From(name+"_Controls.vscript"));
        const auto scriptGuid=VisualScriptParameters::NewId();
        const auto eventsPath=AssetPaths::Text(AssetPaths::From(folder)/AssetPaths::From(name+"_Events"));
        if(!NodeControlTemplates::CopyEvents(assets,eventsPath,script->GetGraph(),files,guids,error))return false;
        if(!script->SaveGraph()){error=script->GetLastError();return false;}
        script->SetScriptPath(scriptsPath);script->SetScriptGuid(scriptGuid);
        files.emplace_back(scriptsPath,script->GetGraph().ToJson());guids[scriptsPath]=scriptGuid;
        const auto guidePath=AssetPaths::Text(AssetPaths::From(folder)/AssetPaths::From(name+"_Guide.assetguide.json"));
        const auto guideGuid=VisualScriptParameters::NewId();
        files.emplace_back(guidePath,NodeControlTemplates::Guide(script->GetGraph()));guids[guidePath]=guideGuid;
        player.AddComponent<AssetGuideComponent>()->guideGuid=guideGuid;
        auto* body = player.AddComponent<RigidbodyComponent>();
        body->SetUseGravity(false);
        body->SetFriction(0);
        body->SetRestitution(0);
        auto* collider = player.AddComponent<ColliderComponent>(
            nullptr, -1,
            options.capsuleCollider ? ColliderComponent::ColliderType::Capsule
                                    : ColliderComponent::ColliderType::Aabb);
        collider->SetRadius(options.capsuleRadius);
        collider->SetHeight(options.capsuleHeight);
        collider->SetCenterOffset({0, options.capsuleHeight * .5f, 0});
        collider->SetHalfExtents({.35f, .9f, .35f});
        collider->SetDebugDrawEnabled(false);
        auto& visual = scene.CreateGameObject("Visual");
        visual.SetParent(&player, false);
        visual.GetTransform().SetLocalPosition({0, .9f, 0});
        if (!options.modelGuid.empty()) {
            auto* renderer = visual.AddComponent<ModelRendererComponent>(
                nullptr, -1, options.modelGuid, options.textureGuid);
            renderer->SetLightingEnabled(false);
            visual.GetTransform().SetLocalScale(
                {options.modelScale, options.modelScale, options.modelScale});
        } else if (kind < 2)
            Quad(visual, {-.35f, -.9f, 0}, {-.35f, .9f, 0}, {.35f, .9f, 0}, {.35f, -.9f, 0},
                 {.12f, .72f, .94f, 1}, options.textureGuid);
        else {
            auto* renderer = visual.AddComponent<PrimitiveRendererComponent>(
                nullptr, PrimitiveRendererComponent::PrimitiveType::Sphere, -1,
                options.textureGuid);
            renderer->SetLightingEnabled(false);
            renderer->SetColor({.12f, .72f, .94f, 1});
            visual.GetTransform().SetLocalScale({.35f, .9f, .35f});
        }
        if (options.includeCamera || test) {
            auto& object = scene.CreateGameObject("Player Camera");
            object.SetParent(&player, false);
            auto* camera = object.AddComponent<CameraComponent>(nullptr, nullptr, nullptr);
            camera->SetInputEnabled(false);
            camera->SetCameraState({0, cameraSettings.height, 0}, 0, kind == 2 ? .2783f : 0,
                                   cameraSettings.distance, kind < 2,
                                   kind < 2 ? .55f : cameraSettings.fov, .03f, 1000);
            object.GetTransform().SetLocalPosition(
                kind == 3  ? Vector3{0, cameraSettings.eyeHeight, 0}
                : kind < 2 ? Vector3{0, cameraSettings.height, -cameraSettings.distance}
                           : Vector3{0, 2.9f, -cameraSettings.distance});
            object.GetTransform().SetLocalRotation({kind == 2 ? .2783f : 0, 0, 0});
            camera->CaptureOwnerTransform();
            auto* rig = player.AddComponent<PlayerCameraRig>();
            rig->settings = cameraSettings;
            rig->settings.automaticUpdate=false;
            rig->targetId = player.GetId();
            rig->cameraId = object.GetId();
            rig->visualId = visual.GetId();
        }
        if (test) {
            Floor(scene, kind);
            auto* text = scene.CreateGameObject("Controls Help").AddComponent<UIElementComponent>();
            text->text =
                "WASD / Left Stick   Jump: Space / A\nRun: Shift / L3   Dash: Q / B\nMouse: Click Game View / Right drag   Esc: Release";
            text->position = {20, 20, 0};
            text->size = {900, 100, 0};
            text->fontSize = 20;
        }
        SceneSerializer serializer;
        std::string json;
        if (!(test ? serializer.SerializeToString(scene, json, error)
                   : serializer.SerializeHierarchyToString(scene, player, json, error)) ||
            !SceneSerializer::ValidateJson(json, error))
            return false;
        const auto path = AssetPaths::Text(
            AssetPaths::From(folder) / AssetPaths::From(name + (test ? "_Test.json" : ".prefab")));
        files.emplace_back(path,json);
        if (!AssetFileOperations::PlanCreate(assets, files, plan, error, guids))
            return false;
        plan.label =
            test ? "操作テストシーンを作成"
                 : std::string("操作テンプレートを作成: ") + PlayerControls::Name(options.kind);
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}
} // namespace
bool Preview(AssetManager& a, const std::string& f, const Options& o, AssetFileOperations::Plan& p,
             std::string& e) {
    return Build(a, f, o, false, p, e);
}
bool PreviewTestScene(AssetManager& a, const std::string& f, const Options& o,
                      AssetFileOperations::Plan& p, std::string& e) {
    return Build(a, f, o, true, p, e);
}
} // namespace GameplayTemplates
