#include "Editor.h"

#include <Windows.h>

#include "AssetManager.h"
#include "CameraComponent.h"
#include "ColliderComponent.h"
#include "DebugCamera.h"
#include "GameObject.h"
#include "Graphics.h"
#include "InputManager.h"
#include "MapScene.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "Scene.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"

namespace {
constexpr float kPi = 3.14159265358979f;
constexpr float kCameraDistance = 0.5f;

std::filesystem::path P(const std::string& text) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

std::string ProjectPath(const std::string& root, const std::string& relative) {
    const auto text = (P(root) / P(relative)).generic_u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

// Every model of a hierarchy, drawn with one colour: the ghost and the "this will be removed" tint.
void DrawTinted(const GameObject& root, const Vector4& color, int texture, float grow) {
    MapPlacement::Box bounds;
    Vector3 center{};
    if (grow != 1.0f && MapScene::WorldBounds(root, bounds)) center = bounds.Center();
    // Slightly larger around the centre, so the tint does not fight with the real surfaces in depth.
    const Matrix4x4 inflate = grow == 1.0f ? MakeIdentity4x4()
                                           : Multiply(Multiply(MakeTranslateMatrix(center * -1.0f), MakeScaleMatrix({grow, grow, grow})),
                                                      MakeTranslateMatrix(center));
    std::vector<const GameObject*> open{&root};
    while (!open.empty()) {
        const GameObject* current = open.back();
        open.pop_back();
        for (const auto* child : current->GetChildren()) open.push_back(child);
        const auto* renderer = current->GetComponent<ModelRendererComponent>();
        Model* model = renderer != nullptr ? renderer->GetModel() : nullptr;
        if (model == nullptr || model->IsSkySphere()) continue;
        model->Draw(Multiply(current->GetTransform().GetWorldMatrix(), inflate), color, texture, renderer->GetUVTransform(), false);
    }
}

ImU32 Rgba(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
} // namespace

const MapPaletteEntry* Editor::MapSelectedEntry() const {
    const auto& guid = mapEdit_.hotbar.slots[static_cast<size_t>(std::clamp(mapEdit_.hotbar.selected, 0, MapHotbar::kSlots - 1))];
    return mapEdit_.palette.Find(guid);
}

float Editor::MapRandom() {
    // A small generator of our own: the same sequence on every PC, no global state touched.
    mapEdit_.randomState = mapEdit_.randomState * 1664525u + 1013904223u;
    return static_cast<float>((mapEdit_.randomState >> 8) & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
}

void Editor::MapToast(const std::string& text) {
    mapEdit_.toast = text;
    mapEdit_.toastUntil = ImGui::GetTime() + 2.0;
}

void Editor::MapLoadPalette(const std::string& path) {
    mapEdit_.palettePath = path;
    mapEdit_.paletteError.clear();
    mapEdit_.palette = {};
    const auto full = ProjectPath(teamRoot_, path);
    std::error_code ec;
    if (std::filesystem::is_regular_file(P(full), ec)) {
        if (!MapPaletteFile::Load(full, mapEdit_.palette, mapEdit_.paletteError)) mapEdit_.palette = {};
    } else {
        // Not made yet: an empty one, written when the first material is added.
        mapEdit_.palette.name = P(path).stem().u8string().empty() ? "パレット" : std::string(reinterpret_cast<const char*>(P(path).stem().u8string().c_str()));
    }
    mapEdit_.hotbar.palettePath = path;
}

void Editor::MapSavePalette() {
    std::string error;
    if (!MapPaletteFile::Save(ProjectPath(teamRoot_, mapEdit_.palettePath), mapEdit_.palette, error)) MapToast(error);
    assetBrowser_.Refresh(); // The new or changed palette file shows in the asset browser.
}

void Editor::BeginMapEdit(Scene& scene) {
    if (mapEdit_.active || isPlaying_ || prefabDocuments_.IsOpen() || graphics_ == nullptr || graphics_->GetEditorCamera() == nullptr ||
        inputManager_ == nullptr) {
        return;
    }
    if (!mapEdit_.hotbarLoaded) {
        mapEdit_.hotbarLoaded = true;
        std::string error;
        mapEdit_.hotbar.Load(teamRoot_, error);
    }
    MapLoadPalette(mapEdit_.hotbar.palettePath.empty() ? MapPaletteFile::DefaultPath(teamRoot_) : mapEdit_.hotbar.palettePath);
    // Start where the scene view camera is, looking the same way, flying (so nothing falls at once).
    const DebugCamera& camera = *graphics_->GetEditorCamera();
    const Vector3 eye = camera.GetPosition();
    Vector3 forward = camera.GetTarget() - eye;
    if (forward.Length() < 1e-5f) forward = {0, 0, 1};
    forward.Normalize();
    mapEdit_.walker.Reset(eye - Vector3{0, mapEdit_.walk.eyeHeight, 0}, std::atan2(forward.x, forward.z),
                          std::asin(std::clamp(forward.y, -1.0f, 1.0f)), true);
    mapEdit_.active = true;
    mapEdit_.inventoryOpen = false;
    mapEdit_.placing = false;
    mapEdit_.ghostGuid.clear();
    mapEdit_.pendingYaw = 0;
    mapEdit_.pendingScale = 1;
    selectedGameObjectId_ = 0;
    MapRebuildGhost(scene);
    MapToast("マップ編集を始めました。Spaceを2回で歩きに切り替え、TABでインベントリ、Escで終了します。");
}

void Editor::EndMapEdit(Scene& scene) {
    if (!mapEdit_.active) return;
    if (mapEdit_.placing && mapEdit_.placedInStroke > 0) {
        CommitHistory(scene, "マップに配置", std::move(mapEdit_.placingBefore), selectedGameObjectId_);
    }
    mapEdit_.placing = false;
    mapEdit_.active = false;
    if (inputManager_ != nullptr) inputManager_->ReleasePointer(&mapEdit_);
    // The scene view camera continues from where the player stood.
    if (graphics_ != nullptr && graphics_->GetEditorCamera() != nullptr) {
        auto& camera = *graphics_->GetEditorCamera();
        Vector3 target{};
        float yaw = 0, pitch = 0;
        mapEdit_.walker.CameraState(mapEdit_.walk, 5.0f, target, yaw, pitch);
        camera.SetState(target, yaw, pitch, 5.0f, false, camera.GetFovY(), camera.GetNearClip(), camera.GetFarClip());
        graphics_->FlushGpu();
    }
    mapEdit_.ghostScene.reset();
    mapEdit_.ghostReady = false;
    std::string error;
    mapEdit_.hotbar.Save(teamRoot_, error);
}

void Editor::MapRebuildGhost(Scene& scene) {
    (void)scene;
    const auto* entry = MapSelectedEntry();
    const std::string guid = entry != nullptr ? entry->guid : std::string{};
    if (guid == mapEdit_.ghostGuid && (mapEdit_.ghostReady || guid.empty())) return;
    mapEdit_.ghostGuid = guid;
    mapEdit_.ghostReady = false;
    if (graphics_ != nullptr && mapEdit_.ghostScene != nullptr) graphics_->FlushGpu();
    mapEdit_.ghostScene.reset();
    if (guid.empty() || assetManager_ == nullptr) return;
    // The ghost is a real instance in a scene of its own: Prefabs with several models look right,
    // and nothing of it reaches the edited scene, its saving or its Undo.
    mapEdit_.ghostScene = std::make_shared<Scene>("Map Ghost");
    mapEdit_.ghostScene->SetAssetManager(assetManager_);
    EditorAssetActions::Request request;
    request.target = EditorAssetActions::Target::Create;
    request.guid = guid;
    uint64_t created = 0;
    std::string error;
    if (!EditorAssetActions::Execute(*mapEdit_.ghostScene, *assetManager_, prefabManager_, request, defaultTextureHandle_,
                                     defaultTextureGuid_, created, error)) {
        mapEdit_.ghostScene.reset();
        MapToast("この素材を読み込めません: " + error);
        return;
    }
    mapEdit_.ghostRoot = created;
    auto* root = mapEdit_.ghostScene->FindGameObject(created);
    if (root == nullptr || !MapScene::LocalBounds(*root, mapEdit_.ghostLocal)) {
        MapToast("この素材には、大きさの分かるモデルがありません。");
        return;
    }
    mapEdit_.ghostReady = true;
}

bool Editor::MapPlace(Scene& scene) {
    const auto* entry = MapSelectedEntry();
    if (entry == nullptr || !mapEdit_.ghostReady || assetManager_ == nullptr) return false;
    EditorAssetActions::Request request;
    request.target = EditorAssetActions::Target::Create;
    request.guid = entry->guid;
    request.parent = MapScene::Category(scene, entry->category).GetId();
    request.atWorldPosition = true;
    request.position = mapEdit_.placement.position;
    uint64_t created = 0;
    std::string error;
    if (!EditorAssetActions::Execute(scene, *assetManager_, prefabManager_, request, defaultTextureHandle_, defaultTextureGuid_,
                                     created, error)) {
        MapToast("置けませんでした: " + error);
        return false;
    }
    auto* object = scene.FindGameObject(created);
    if (object == nullptr) return false;
    const float scale = entry->scale * mapEdit_.pendingScale;
    object->GetTransform().SetLocalRotation({0, mapEdit_.placement.yaw, 0});
    object->GetTransform().SetLocalScale({scale, scale, scale});
    if (entry->collider && graphics_ != nullptr) {
        const MapPlacement::Box scaled{mapEdit_.ghostLocal.min * scale, mapEdit_.ghostLocal.max * scale};
        MapScene::FitCollider(*object, mapEdit_.ghostLocal, graphics_->GetPrimitiveDrawer(), defaultTextureHandle_,
                              entry->shapeCollider || MapScene::LooksLikeGround(scaled));
    }
    mapEdit_.lastPlaced = mapEdit_.placement.position;
    mapEdit_.lastPlaceTime = ImGui::GetTime();
    ++mapEdit_.placedInStroke;
    // Natural things get a new random turn and size for the next one; the ghost shows it at once.
    mapEdit_.pendingYaw = entry->randomYaw ? MapRandom() * 2 * kPi : 0;
    mapEdit_.pendingScale = entry->randomScaleMax > entry->randomScaleMin
                                ? entry->randomScaleMin + (entry->randomScaleMax - entry->randomScaleMin) * MapRandom()
                                : 1.0f;
    return true;
}

void Editor::MapRemoveAimed(Scene& scene) {
    auto* hit = scene.FindGameObject(mapEdit_.aimObject);
    if (hit == nullptr || hit->IsPendingDestroy()) return;
    GameObject* target = MapScene::InstanceOf(*hit);
    if (target == nullptr || MapScene::IsContainer(*target)) return;
    if (target->GetComponent<CameraComponent>() != nullptr) {
        MapToast("カメラは撤去できません。");
        return;
    }
    std::string before;
    if (!CaptureSceneSnapshot(scene, before)) return;
    const std::string name = target->GetName();
    if (graphics_ != nullptr) graphics_->FlushGpu();
    scene.DestroyGameObject(*target);
    if (selectedGameObjectId_ == target->GetId()) selectedGameObjectId_ = 0;
    CommitHistory(scene, "マップから撤去", std::move(before), selectedGameObjectId_);
    mapEdit_.aimObject = 0;
    MapToast("撤去しました: " + name + "（Ctrl+Zで戻せます）");
}

void Editor::MapPickAimed(Scene& scene) {
    auto* hit = scene.FindGameObject(mapEdit_.aimObject);
    if (hit == nullptr) return;
    const auto guid = MapScene::AssetOf(*MapScene::InstanceOf(*hit));
    if (guid.empty() || assetManager_ == nullptr) {
        MapToast("これは素材から置かれた物ではありません。");
        return;
    }
    auto& slots = mapEdit_.hotbar.slots;
    for (int i = 0; i < MapHotbar::kSlots; ++i) {
        if (slots[static_cast<size_t>(i)] == guid) {
            mapEdit_.hotbar.selected = i;
            MapRebuildGhost(scene);
            return;
        }
    }
    if (mapEdit_.palette.Find(guid) == nullptr) {
        const auto path = assetManager_->GetAssetPath(guid);
        mapEdit_.palette.Add(guid, reinterpret_cast<const char*>(P(path).stem().u8string().c_str()));
        MapSavePalette();
    }
    slots[static_cast<size_t>(mapEdit_.hotbar.selected)] = guid;
    MapRebuildGhost(scene);
    if (const auto* entry = MapSelectedEntry()) MapToast("拾いました: " + entry->name);
}

void Editor::UpdateMapEdit(Scene& scene, float left, float top, float width, float height) {
    auto& state = mapEdit_;
    auto* input = inputManager_;
    auto* camera = graphics_ != nullptr ? graphics_->GetEditorCamera() : nullptr;
    if (!state.active || input == nullptr || camera == nullptr) return;
    const double now = ImGui::GetTime();
    const bool typing = ImGui::GetIO().WantTextInput;
    state.pointerCaptured = input->IsPointerCapturedBy(&state);
    const ImVec2 mouse = ImGui::GetMousePos();
    const bool overView = mouse.x >= left && mouse.y >= top && mouse.x < left + width && mouse.y < top + height;

    // Esc: free the mouse first, then leave. A click on the view takes the mouse back.
    if (!typing && input->IsKeyTriggered(VK_ESCAPE)) {
        if (state.inventoryOpen) {
            state.inventoryOpen = false;
        } else if (state.pointerCaptured) {
            input->ReleasePointer(&state);
            state.pointerCaptured = false;
        } else {
            EndMapEdit(scene);
            return;
        }
    }
    if (!typing && input->IsKeyTriggered(VK_TAB)) {
        state.inventoryOpen = !state.inventoryOpen;
        std::string error;
        if (!state.inventoryOpen) state.hotbar.Save(teamRoot_, error); // Slots changed in the inventory are kept.
        if (state.inventoryOpen) input->ReleasePointer(&state);
    }
    if (!state.pointerCaptured && !state.inventoryOpen && overView && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        state.pointerCaptured = input->CapturePointer(&state);
        state.mouseBlocked = true; // This click only caught the mouse.
    }
    const bool controls = state.pointerCaptured && !state.inventoryOpen && !typing;
    {
        // The click that brings the window to the front must not remove what the crosshair is on.
        DWORD process = 0;
        const HWND front = GetForegroundWindow();
        if (front != nullptr) GetWindowThreadProcessId(front, &process);
        const bool focused = process == GetCurrentProcessId();
        const bool anyButton = input->IsMousePressed(MouseButton::Left) || input->IsMousePressed(MouseButton::Right) ||
                               input->IsMousePressed(MouseButton::Middle);
        if (!focused || !controls) {
            state.mouseBlocked = true;
        } else if (state.mouseBlocked && !anyButton) {
            state.mouseBlocked = false;
        }
    }
    const bool clicks = controls && !state.mouseBlocked;

    // Walking and flying.
    MapWalker::Input move;
    if (controls) {
        move.forward = input->IsKeyPressed('W');
        move.back = input->IsKeyPressed('S');
        move.left = input->IsKeyPressed('A');
        move.right = input->IsKeyPressed('D');
        move.sprint = input->IsKeyPressed(VK_SHIFT);
        move.jumpHeld = input->IsKeyPressed(VK_SPACE);
        move.jumpPressed = input->IsKeyTriggered(VK_SPACE);
        move.descend = input->IsKeyPressed(VK_CONTROL) || input->IsKeyPressed('C');
        const POINT delta = input->GetMouseDelta();
        move.lookX = static_cast<float>(delta.x);
        move.lookY = static_cast<float>(delta.y);
    }
    // A stalled frame (loading, a dialog) must not throw the player across the map.
    move.deltaTime = (std::min)(ImGui::GetIO().DeltaTime, 0.05f);
    move.time = now;
    const auto& walk = state.walk;
    const auto sweep = [&scene, &walk](const Vector3& feet, const Vector3& delta, Vector3& normal) -> float {
        const float length = delta.Length();
        if (length < 1e-6f) return 1.0f;
        ColliderComponent::WorldCapsule capsule;
        capsule.radius = walk.radius;
        capsule.a = feet + Vector3{0, walk.radius, 0};
        capsule.b = feet + Vector3{0, walk.height - walk.radius, 0};
        Scene::CapsuleHit hit;
        if (!scene.CapsuleCast(capsule, delta, hit, 0.01f)) return 1.0f;
        if (hit.startedOverlapping) return 1.0f; // Inside something already: never trap the player.
        normal = hit.normal;
        return (std::max)(0.0f, (hit.distance - 0.001f) / length);
    };
    state.walker.Update(move, walk, sweep);
    {
        Vector3 target{};
        float yaw = 0, pitch = 0;
        state.walker.CameraState(walk, kCameraDistance, target, yaw, pitch);
        camera->SetState(target, yaw, pitch, kCameraDistance, false, camera->GetFovY(), 0.05f, camera->GetFarClip());
    }

    // Choosing from the hotbar, turning, the grid.
    bool hotbarChanged = false;
    if (controls) {
        for (int i = 0; i < MapHotbar::kSlots; ++i) {
            if (input->IsKeyTriggered('1' + i)) {
                state.hotbar.selected = i;
                hotbarChanged = true;
            }
        }
        const int wheel = input->GetMouseWheelDelta();
        if (wheel != 0 && input->IsKeyPressed(VK_SHIFT)) {
            // Shift+wheel: lift or lower what is being placed, one step per notch.
            state.heightSteps = std::clamp(state.heightSteps + (wheel > 0 ? 1 : -1), -64, 256);
        } else if (wheel != 0) {
            state.hotbar.selected = (state.hotbar.selected + (wheel > 0 ? -1 : 1) + MapHotbar::kSlots) % MapHotbar::kSlots;
            hotbarChanged = true;
        }
        if (input->IsKeyTriggered('R')) state.yaw = MapPlacement::StepYaw(state.yaw, state.hotbar.grid, input->IsKeyPressed(VK_SHIFT) ? -1 : 1);
        if (input->IsKeyTriggered('G')) {
            state.hotbar.grid = !state.hotbar.grid;
            MapToast(state.hotbar.grid ? "グリッド設置" : "自由設置");
        }
        if (input->IsKeyTriggered(VK_PRIOR)) ++state.heightSteps;
        if (input->IsKeyTriggered(VK_NEXT)) --state.heightSteps;
        if (input->IsKeyTriggered(VK_HOME)) state.heightSteps = 0;
        if (input->IsKeyTriggered(VK_OEM_4)) state.hotbar.gridSize = (std::max)(0.125f, state.hotbar.gridSize * 0.5f);
        if (input->IsKeyTriggered(VK_OEM_6)) state.hotbar.gridSize = (std::min)(16.0f, state.hotbar.gridSize * 2.0f);
    }
    if (hotbarChanged) {
        state.pendingYaw = 0;
        state.pendingScale = 1;
        if (const auto* entry = MapSelectedEntry()) {
            MapToast(entry->name);
            if (entry->randomYaw) state.pendingYaw = MapRandom() * 2 * kPi;
        }
    }
    MapRebuildGhost(scene);

    // What the crosshair points at: colliders, model boxes, and the floor at height 0.
    const Vector3 eye = state.walker.Eye(walk);
    const Vector3 direction = state.walker.Forward();
    state.aimHit = false;
    state.aimObject = 0;
    float best = state.reach;
    Scene::RaycastHit rayHit;
    // Colliders count only for things without a visible mesh to aim at (invisible walls and such): an old
    // box collider over uneven ground would otherwise catch the crosshair above the real surface.
    const auto hasMesh = [](const GameObject* object) {
        const auto* renderer = object != nullptr ? object->GetComponent<ModelRendererComponent>() : nullptr;
        const Model* model = renderer != nullptr && renderer->IsEnabled() ? renderer->GetModel() : nullptr;
        return model != nullptr && model->HasBounds() && !model->IsSkySphere();
    };
    if (scene.Raycast(eye, direction, state.reach, rayHit) && rayHit.distance > 0.0f && !hasMesh(rayHit.object)) {
        best = rayHit.distance;
        state.aimHit = true;
        state.aimPoint = rayHit.point;
        state.aimNormal = rayHit.normal;
        state.aimObject = rayHit.object != nullptr ? rayHit.object->GetId() : 0;
    }
    for (const auto& owned : scene.GetGameObjects()) {
        const GameObject& object = *owned;
        if (object.IsPendingDestroy() || !object.IsActiveInHierarchy()) continue;
        const auto* renderer = object.GetComponent<ModelRendererComponent>();
        const Model* model = renderer != nullptr && renderer->IsEnabled() ? renderer->GetModel() : nullptr;
        if (model == nullptr || !model->HasBounds() || model->IsSkySphere()) continue;
        float distance = 0;
        Vector3 normal{};
        const Matrix4x4 world = object.GetTransform().GetWorldMatrix();
        // The box first (cheap), then the real surface: uneven ground is aimed where it is seen, not at
        // the top of its box. Standing inside a big box (a whole terrain) still reaches its triangles.
        if (!MapPlacement::RayOrientedBox(eye, direction, {model->GetBoundsMin(), model->GetBoundsMax()}, world, distance, normal) ||
            distance >= best) {
            continue;
        }
        if (const auto& triangles = model->GetRayTracingTriangles(); !triangles.empty()) {
            if (!MapPlacement::RayTriangles(eye, direction, triangles, world, distance, normal)) continue;
        }
        if (distance > 0.0f && distance < best) {
            best = distance;
            state.aimHit = true;
            state.aimPoint = eye + direction * distance;
            state.aimNormal = normal;
            state.aimObject = object.GetId();
        }
    }
    if (walk.groundPlane && direction.y < -1e-4f) {
        const float distance = -eye.y / direction.y;
        if (distance > 0 && distance < best) {
            state.aimHit = true;
            state.aimPoint = eye + direction * distance;
            state.aimPoint.y = 0;
            state.aimNormal = {0, 1, 0};
            state.aimObject = 0;
        }
    }

    // Where the selected thing would go, and whether it may.
    const auto* entry = MapSelectedEntry();
    state.placementShown = false;
    state.placementValid = false;
    state.placementReason.clear();
    if (entry != nullptr && state.ghostReady && state.aimHit) {
        MapPlacement::Settings settings;
        settings.grid = state.hotbar.grid;
        settings.gridSize = entry->gridSize > 0 ? entry->gridSize : state.hotbar.gridSize;
        settings.heightSteps = state.heightSteps;
        settings.freeHeightStep = state.hotbar.gridSize * 0.25f; // [ ] makes free heights finer or coarser too.
        const float scale = entry->scale * state.pendingScale;
        const float yaw = state.yaw + entry->yawDegrees * kPi / 180.0f + state.pendingYaw;
        state.placement = MapPlacement::Place(state.aimPoint, state.aimNormal, state.ghostLocal, {scale, scale, scale}, yaw, settings);
        state.placementShown = true;
        state.placementValid = true;
        {
            // Never build the player in: the body's box is kept clear, as in block games.
            const Vector3 feet = state.walker.Feet();
            const MapPlacement::Box body{{feet.x - walk.radius, feet.y, feet.z - walk.radius},
                                         {feet.x + walk.radius, feet.y + walk.height, feet.z + walk.radius}};
            if (MapPlacement::Overlaps(state.placement.world, body, 0.02f)) {
                state.placementValid = false;
                state.placementReason = "自分と重なっています。少し離れてください";
            }
        }
        // What the ghost stands on never blocks it: the aimed thing, and anything whose top it only sinks into a little.
        GameObject* aimed = scene.FindGameObject(state.aimObject);
        const GameObject* support = aimed != nullptr ? MapScene::InstanceOf(*aimed) : nullptr;
        for (const auto& owned : scene.GetGameObjects()) {
            if (!state.placementValid) break;
            GameObject& object = *owned;
            if (object.IsPendingDestroy() || !object.IsActiveInHierarchy() || object.GetComponent<ModelRendererComponent>() == nullptr) continue;
            if (support != nullptr && MapScene::InstanceOf(object) == support) continue;
            const auto* model = object.GetComponent<ModelRendererComponent>()->GetModel();
            if (model == nullptr || !model->HasBounds() || model->IsSkySphere()) continue;
            MapPlacement::Box box{{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}};
            const Matrix4x4 world = object.GetTransform().GetWorldMatrix();
            const auto& lo = model->GetBoundsMin();
            const auto& hi = model->GetBoundsMax();
            for (int corner = 0; corner < 8; ++corner) {
                const Vector3 p = Transform({corner & 1 ? hi.x : lo.x, corner & 2 ? hi.y : lo.y, corner & 4 ? hi.z : lo.z}, world);
                box.min = {(std::min)(box.min.x, p.x), (std::min)(box.min.y, p.y), (std::min)(box.min.z, p.z)};
                box.max = {(std::max)(box.max.x, p.x), (std::max)(box.max.y, p.y), (std::max)(box.max.z, p.z)};
            }
            if (MapPlacement::Overlaps(state.placement.world, box, 0.02f) && !MapPlacement::RestsOn(state.placement.world, box)) {
                state.placementValid = false;
                state.placementReason = "ほかの物と重なっています（Altを押しながらなら置けます）";
                break;
            }
        }
        const bool hitsBody = state.placementReason.rfind("自分", 0) == 0;
        if (!state.placementValid && !hitsBody && controls && input->IsKeyPressed(VK_MENU)) state.placementValid = true;
    } else if (entry == nullptr) {
        state.placementReason = state.hotbar.slots[static_cast<size_t>(state.hotbar.selected)].empty()
                                    ? "この枠は空です。TABでインベントリを開いて素材を入れてください"
                                    : "パレットにない素材です";
    } else if (!state.aimHit) {
        state.placementReason = "届く範囲に置ける面がありません";
    }

    // Right: place (held on the grid: keep placing along it). Left: remove. Middle: pick.
    if (clicks && input->IsMouseTriggered(MouseButton::Right) && !state.placing) {
        state.placing = CaptureSceneSnapshot(scene, state.placingBefore);
        state.placedInStroke = 0;
        if (state.placing && state.placementShown && state.placementValid) MapPlace(scene);
    } else if (state.placing && controls && input->IsMousePressed(MouseButton::Right) && state.hotbar.grid && state.placementShown &&
               state.placementValid && now - state.lastPlaceTime > 0.12 &&
               (state.placement.position - state.lastPlaced).Length() > 0.001f) {
        MapPlace(scene);
    }
    if (state.placing && (!input->IsMousePressed(MouseButton::Right) || !controls)) {
        if (state.placedInStroke > 0) {
            CommitHistory(scene, state.placedInStroke > 1 ? "マップに配置（" + std::to_string(state.placedInStroke) + "個）" : "マップに配置",
                          std::move(state.placingBefore), selectedGameObjectId_);
        }
        state.placing = false;
        state.placingBefore.clear();
    }
    if (clicks && input->IsMouseTriggered(MouseButton::Left)) MapRemoveAimed(scene);
    if (clicks && input->IsMouseTriggered(MouseButton::Middle)) MapPickAimed(scene);
    if (hotbarChanged) {
        std::string error;
        state.hotbar.Save(teamRoot_, error);
    }

    // The overlay: crosshair, status, hotbar, messages.
    auto* draw = ImGui::GetWindowDrawList();
    const ImVec2 center{left + width * 0.5f, top + height * 0.5f};
    for (const auto& [color, thickness] : {std::pair{Rgba(0, 0, 0, 160), 4.0f}, std::pair{Rgba(255, 255, 255), 2.0f}}) {
        draw->AddLine({center.x - 9, center.y}, {center.x + 9, center.y}, color, thickness);
        draw->AddLine({center.x, center.y - 9}, {center.x, center.y + 9}, color, thickness);
    }
    if (!state.placementReason.empty() && (state.placementShown || entry == nullptr || !state.aimHit)) {
        const ImVec2 size = ImGui::CalcTextSize(state.placementReason.c_str());
        const ImVec2 at{center.x - size.x * 0.5f, center.y + 22};
        draw->AddRectFilled({at.x - 6, at.y - 3}, {at.x + size.x + 6, at.y + size.y + 3}, Rgba(0, 0, 0, 150), 4);
        draw->AddText(at, state.placementShown ? Rgba(255, 140, 120) : Rgba(230, 230, 230), state.placementReason.c_str());
    }
    // Lifted or sunk: the footprint on the surface, a line up to the ghost, and how far, so the height reads at a glance.
    if (state.placementShown && std::fabs(state.placement.heightOffset) > 1e-4f) {
        const Matrix4x4& viewProjection = camera->GetViewProjectionMatrix();
        const auto project = [&](const Vector3& p, ImVec2& out) {
            const float w = p.x * viewProjection.m[0][3] + p.y * viewProjection.m[1][3] + p.z * viewProjection.m[2][3] + viewProjection.m[3][3];
            if (w < 0.05f) return false; // Behind the eye.
            const Vector3 ndc = Transform(p, viewProjection);
            out = {left + (ndc.x * 0.5f + 0.5f) * width, top + (0.5f - ndc.y * 0.5f) * height};
            return true;
        };
        const auto& box = state.placement.world;
        const float baseY = box.min.y - state.placement.heightOffset;
        const ImU32 guide = state.placementValid ? Rgba(120, 255, 150, 230) : Rgba(255, 130, 110, 230);
        const Vector3 corners[4] = {{box.min.x, baseY, box.min.z}, {box.max.x, baseY, box.min.z}, {box.max.x, baseY, box.max.z}, {box.min.x, baseY, box.max.z}};
        ImVec2 footprint[4];
        bool visible = true;
        for (int i = 0; i < 4; ++i) visible = visible && project(corners[i], footprint[i]);
        if (visible) {
            draw->AddPolyline(footprint, 4, Rgba(0, 0, 0, 140), ImDrawFlags_Closed, 4.0f);
            draw->AddPolyline(footprint, 4, guide, ImDrawFlags_Closed, 2.0f);
        }
        const Vector3 middle = box.Center();
        ImVec2 from, to;
        if (project({middle.x, baseY, middle.z}, from) && project({middle.x, box.min.y, middle.z}, to)) {
            draw->AddLine(from, to, Rgba(0, 0, 0, 140), 4.0f);
            draw->AddLine(from, to, guide, 2.0f);
            char label[32];
            std::snprintf(label, sizeof(label), "%+.2fm", state.placement.heightOffset);
            const ImVec2 at{(from.x + to.x) * 0.5f + 8, (from.y + to.y) * 0.5f - ImGui::GetTextLineHeight() * 0.5f};
            const ImVec2 size = ImGui::CalcTextSize(label);
            draw->AddRectFilled({at.x - 4, at.y - 2}, {at.x + size.x + 4, at.y + size.y + 2}, Rgba(0, 0, 0, 160), 3);
            draw->AddText(at, guide, label);
        }
    }

    char status[256];
    const Vector3 feet = state.walker.Feet();
    const float heightStep = state.hotbar.grid ? state.hotbar.gridSize : state.hotbar.gridSize * 0.25f;
    std::snprintf(status, sizeof(status), "%s  |  %s %gm  |  回転 %d°  |  高さ %+.2fm  |  %s  |  足元 (%.1f, %.1f, %.1f)%s",
                  state.walker.Flying() ? "飛行" : "歩き", state.hotbar.grid ? "グリッド" : "自由", state.hotbar.gridSize,
                  static_cast<int>(std::lround(state.yaw * 180.0f / kPi)) % 360, static_cast<float>(state.heightSteps) * heightStep,
                  state.palette.name.c_str(), feet.x, feet.y, feet.z, state.pointerCaptured ? "" : "  （マウス解放中）");
    const char* help = "WASD 移動 / Shift 加速 / Space ジャンプ・2回で飛行 / Ctrl・C 降下 / 右 置く / 左 撤去 / ホイール押し 拾う\n"
                       "1-9・ホイール 選ぶ / Shift+ホイール 高さ（Homeで戻す） / R 回転 / G グリッド切替 / [ ] グリッドの大きさ / TAB インベントリ / Esc 終了";
    draw->AddRectFilled({left + 8, top + 8}, {left + 8 + ImGui::CalcTextSize(help).x + 16, top + 8 + ImGui::GetTextLineHeight() * 3 + 16},
                        Rgba(0, 0, 0, 140), 6);
    draw->AddText({left + 16, top + 14}, Rgba(255, 220, 120), status);
    draw->AddText({left + 16, top + 14 + ImGui::GetTextLineHeight()}, Rgba(210, 210, 210), help);

    // The hotbar at the bottom.
    const float slot = (std::min)(64.0f, (width - 40) / MapHotbar::kSlots);
    const float barWidth = slot * MapHotbar::kSlots;
    const ImVec2 bar{center.x - barWidth * 0.5f, top + height - slot - 14};
    for (int i = 0; i < MapHotbar::kSlots; ++i) {
        const ImVec2 a{bar.x + slot * static_cast<float>(i) + 2, bar.y}, b{a.x + slot - 4, bar.y + slot - 4};
        const bool selected = i == state.hotbar.selected;
        draw->AddRectFilled(a, b, Rgba(20, 22, 28, 190), 4);
        draw->AddRect(a, b, selected ? Rgba(255, 255, 255) : Rgba(110, 110, 120), 4, ImDrawFlags_None, selected ? 3.0f : 1.0f);
        char number[4];
        std::snprintf(number, sizeof(number), "%d", i + 1);
        draw->AddText({a.x + 4, a.y + 2}, Rgba(180, 180, 190), number);
        if (const auto* item = state.palette.Find(state.hotbar.slots[static_cast<size_t>(i)])) {
            const ImVec4 clip{a.x + 3, a.y, b.x - 3, b.y};
            draw->AddText(ImGui::GetFont(), ImGui::GetFontSize() * 0.85f, {a.x + 4, a.y + slot * 0.45f}, Rgba(240, 240, 240),
                          item->name.c_str(), nullptr, slot - 10, &clip);
        }
    }
    if (now < state.toastUntil && !state.toast.empty()) {
        const ImVec2 size = ImGui::CalcTextSize(state.toast.c_str());
        const ImVec2 at{center.x - size.x * 0.5f, bar.y - size.y - 14};
        draw->AddRectFilled({at.x - 8, at.y - 4}, {at.x + size.x + 8, at.y + size.y + 4}, Rgba(0, 0, 0, 170), 4);
        draw->AddText(at, Rgba(255, 255, 255), state.toast.c_str());
    }
    if (!state.pointerCaptured && !state.inventoryOpen) {
        const char* text = "クリックで操作を再開  /  Esc でマップ編集を終了";
        const ImVec2 size = ImGui::CalcTextSize(text);
        draw->AddRectFilled({center.x - size.x * 0.5f - 12, center.y - 60}, {center.x + size.x * 0.5f + 12, center.y - 60 + size.y + 12},
                            Rgba(0, 0, 0, 190), 6);
        draw->AddText({center.x - size.x * 0.5f, center.y - 54}, Rgba(255, 255, 255), text);
    }
}

void Editor::RenderMapGhost(Scene& scene) {
    auto& state = mapEdit_;
    if (!state.active) return;
    if (state.placementShown && state.ghostReady && state.ghostScene != nullptr) {
        if (auto* root = state.ghostScene->FindGameObject(state.ghostRoot)) {
            const auto* entry = MapSelectedEntry();
            const float scale = (entry != nullptr ? entry->scale : 1.0f) * state.pendingScale;
            root->GetTransform().SetLocalPosition(state.placement.position);
            root->GetTransform().SetLocalRotation({0, state.placement.yaw, 0});
            root->GetTransform().SetLocalScale({scale, scale, scale});
            DrawTinted(*root, state.placementValid ? Vector4{0.35f, 1.0f, 0.45f, 0.5f} : Vector4{1.0f, 0.3f, 0.25f, 0.5f},
                       defaultTextureHandle_, 1.0f);
        }
    }
    // What a left click would remove, faintly red.
    if (auto* hit = scene.FindGameObject(state.aimObject); hit != nullptr && !hit->IsPendingDestroy()) {
        GameObject* target = MapScene::InstanceOf(*hit);
        if (target != nullptr && !MapScene::IsContainer(*target)) DrawTinted(*target, {1.0f, 0.25f, 0.2f, 0.22f}, defaultTextureHandle_, 1.02f);
    }
}

void Editor::DrawMapInventory(Scene& scene) {
    auto& state = mapEdit_;
    if (!state.active || !state.inventoryOpen) return;
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos({viewport->WorkPos.x + viewport->WorkSize.x * 0.5f, viewport->WorkPos.y + viewport->WorkSize.y * 0.5f},
                            ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({760, 560}, ImGuiCond_FirstUseEver);
    bool open = true;
    if (!ImGui::Begin("インベントリ###MapInventory", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
        ImGui::End();
        return;
    }
    if (!open) state.inventoryOpen = false;
    // TAB closes the inventory; ImGui must not take it to move into a text box (which would read as typing).
    ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);

    // The palette: which file, a new one.
    ImGui::SetNextItemWidth(300);
    if (ImGui::BeginCombo("パレット###MapPaletteFile", state.palettePath.c_str())) {
        for (const auto& path : MapPaletteFile::List(teamRoot_)) { // Only read while the list is open.
            if (ImGui::Selectable(path.c_str(), path == state.palettePath)) {
                MapLoadPalette(path);
                MapRebuildGhost(scene);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160);
    ImGui::InputTextWithHint("###MapNewPalette", "新しいパレットの名前", state.newPaletteName.data(), state.newPaletteName.size());
    ImGui::SameLine();
    if (ImGui::Button("作成###MapCreatePalette") && state.newPaletteName[0] != 0) {
        const std::string name = state.newPaletteName.data();
        if (name.find_first_of("\\/:*?\"<>|") != std::string::npos) {
            MapToast("名前に使えない文字があります。");
        } else {
            state.palettePath = "Resources/MapPalettes/" + name + MapPaletteFile::kExtension;
            state.palette = {};
            state.palette.name = name;
            state.hotbar.palettePath = state.palettePath;
            MapSavePalette();
            state.newPaletteName.fill(0);
        }
    }
    if (!state.paletteError.empty()) ImGui::TextColored({1, 0.5f, 0.4f, 1}, "%s", state.paletteError.c_str());

    // The hotbar: drop materials on a slot, click to choose, right-click to empty.
    ImGui::SeparatorText("ホットバー（1〜9）");
    for (int i = 0; i < MapHotbar::kSlots; ++i) {
        ImGui::PushID(i);
        if (i > 0) ImGui::SameLine();
        const auto* item = state.palette.Find(state.hotbar.slots[static_cast<size_t>(i)]);
        const std::string label = std::to_string(i + 1) + "\n" + (item != nullptr ? item->name : std::string("—"));
        ImGui::PushStyleColor(ImGuiCol_Border, i == state.hotbar.selected ? ImVec4(1, 1, 1, 1) : ImVec4(0.4f, 0.4f, 0.45f, 1));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, i == state.hotbar.selected ? 2.0f : 1.0f);
        if (ImGui::Button(label.c_str(), {76, 56})) {
            state.hotbar.selected = i;
            MapRebuildGhost(scene);
        }
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        if (ImGui::BeginPopupContextItem("MapSlot")) {
            if (ImGui::MenuItem("空にする")) {
                state.hotbar.slots[static_cast<size_t>(i)].clear();
                MapRebuildGhost(scene);
            }
            ImGui::EndPopup();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const auto* payload = ImGui::AcceptDragDropPayload("CG2_MAP_ENTRY")) {
                state.hotbar.slots[static_cast<size_t>(i)] = static_cast<const char*>(payload->Data);
                state.hotbar.selected = i;
                MapRebuildGhost(scene);
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::PopID();
    }

    // The materials: categories, search, tiles; drop assets from the asset browser to add them.
    ImGui::SeparatorText("素材");
    const auto categories = state.palette.Categories();
    if (ImGui::BeginTabBar("MapCategories")) {
        if (ImGui::BeginTabItem("すべて")) {
            state.inventoryCategory.clear();
            ImGui::EndTabItem();
        }
        for (const auto& category : categories) {
            if (ImGui::BeginTabItem(category.c_str())) {
                state.inventoryCategory = category;
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
    ImGui::SetNextItemWidth(220);
    ImGui::InputTextWithHint("###MapSearch", "名前で探す", state.inventorySearch.data(), state.inventorySearch.size());
    ImGui::BeginChild("MapTiles", {0, -ImGui::GetTextLineHeightWithSpacing() * 2.2f}, true);
    const float tile = 112;
    const int columns = (std::max)(1, static_cast<int>(ImGui::GetContentRegionAvail().x / (tile + 8)));
    const std::string search = state.inventorySearch.data();
    int shown = 0;
    std::string removeGuid;
    for (auto& item : state.palette.entries) {
        if (!state.inventoryCategory.empty() && item.category != state.inventoryCategory) continue;
        if (!search.empty() && item.name.find(search) == std::string::npos) continue;
        ImGui::PushID(item.guid.c_str());
        if (shown % columns != 0) ImGui::SameLine();
        ++shown;
        const auto* record = assetManager_ != nullptr ? assetManager_->FindAsset(item.guid) : nullptr;
        const std::string label = item.name + "\n" + (record == nullptr ? "（見つかりません）" : item.category);
        if (ImGui::Button(label.c_str(), {tile, 64})) {
            state.hotbar.slots[static_cast<size_t>(state.hotbar.selected)] = item.guid;
            MapRebuildGhost(scene);
        }
        ImGui::SetItemTooltip("クリック: 選んでいる枠に入れる / ドラッグ: ホットバーの枠へ / 右クリック: 設定");
        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("CG2_MAP_ENTRY", item.guid.c_str(), item.guid.size() + 1);
            ImGui::TextUnformatted(item.name.c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginPopupContextItem("MapEntry")) {
            bool changed = false;
            char name[128]{}, category[64]{};
            std::snprintf(name, sizeof(name), "%s", item.name.c_str());
            std::snprintf(category, sizeof(category), "%s", item.category.c_str());
            ImGui::SetNextItemWidth(200);
            if (ImGui::InputText("名前", name, sizeof(name))) {
                item.name = name;
                changed = true;
            }
            ImGui::SetNextItemWidth(200);
            if (ImGui::InputText("分類", category, sizeof(category))) {
                item.category = category;
                changed = true;
            }
            ImGui::SetNextItemWidth(200);
            changed |= ImGui::DragFloat("グリッド（0=共通）", &item.gridSize, 0.05f, 0, 16, "%.2f m");
            ImGui::SetNextItemWidth(200);
            changed |= ImGui::DragFloat("大きさ", &item.scale, 0.01f, 0.01f, 100, "%.2f");
            ImGui::SetNextItemWidth(200);
            changed |= ImGui::DragFloat("最初の回転", &item.yawDegrees, 1, -360, 360, "%.0f°");
            changed |= ImGui::Checkbox("当たり判定を付ける", &item.collider);
            ImGui::BeginDisabled(!item.collider);
            changed |= ImGui::Checkbox("モデルの形で当たり判定（地面・坂）", &item.shapeCollider);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("オフでも、広くて平たいモデル（4m以上）は自動でモデルの形になります。");
            }
            changed |= ImGui::Checkbox("回転をばらつかせる（木や岩）", &item.randomYaw);
            ImGui::SetNextItemWidth(200);
            changed |= ImGui::DragFloatRange2("大きさのばらつき", &item.randomScaleMin, &item.randomScaleMax, 0.01f, 0.1f, 10, "%.2f", "%.2f");
            if (changed) {
                item.randomScaleMax = (std::max)(item.randomScaleMax, item.randomScaleMin);
                MapSavePalette();
                state.ghostGuid.clear(); // Size changes show on the ghost.
            }
            ImGui::Separator();
            if (ImGui::MenuItem("パレットから外す")) removeGuid = item.guid;
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    if (shown == 0) {
        ImGui::TextDisabled(state.palette.entries.empty() ? "まだ素材がありません。アセット画面からモデルやPrefabを、この枠にドラッグしてください。"
                                                          : "見つかりません。");
    }
    ImGui::EndChild();
    // Dropping an asset anywhere on the tiles adds it to the palette.
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID")) {
            const std::string guid = static_cast<const char*>(payload->Data);
            const auto* record = assetManager_ != nullptr ? assetManager_->FindAsset(guid) : nullptr;
            if (record == nullptr || (record->type != AssetType::Model && record->type != AssetType::Prefab)) {
                MapToast("モデルかPrefabだけを登録できます。");
            } else {
                const size_t index = state.palette.Add(guid, reinterpret_cast<const char*>(P(record->filePath).stem().u8string().c_str()));
                if (!state.inventoryCategory.empty()) state.palette.entries[index].category = state.inventoryCategory;
                // Fill the first empty hotbar slot, so a new material can be placed right away.
                for (auto& slot : state.hotbar.slots) {
                    if (slot.empty()) {
                        slot = guid;
                        break;
                    }
                }
                MapSavePalette();
                MapRebuildGhost(scene);
                MapToast("登録しました: " + state.palette.entries[index].name);
            }
        }
        ImGui::EndDragDropTarget();
    }
    if (!removeGuid.empty()) {
        std::erase_if(state.palette.entries, [&](const MapPaletteEntry& e) { return e.guid == removeGuid; });
        for (auto& slot : state.hotbar.slots) {
            if (slot == removeGuid) slot.clear();
        }
        MapSavePalette();
        MapRebuildGhost(scene);
    }
    ImGui::TextDisabled("アセット画面からモデルやPrefabを上の枠にドラッグすると登録できます。パレットはチームで共有、ホットバーは自分だけの設定です。TABで閉じます。");
    ImGui::PopItemFlag();
    ImGui::End();
}
#else
const MapPaletteEntry* Editor::MapSelectedEntry() const { return nullptr; }
float Editor::MapRandom() { return 0; }
void Editor::MapToast(const std::string&) {}
void Editor::MapLoadPalette(const std::string&) {}
void Editor::MapSavePalette() {}
void Editor::BeginMapEdit(Scene&) {}
void Editor::EndMapEdit(Scene&) {}
void Editor::MapRebuildGhost(Scene&) {}
bool Editor::MapPlace(Scene&) { return false; }
void Editor::MapRemoveAimed(Scene&) {}
void Editor::MapPickAimed(Scene&) {}
void Editor::UpdateMapEdit(Scene&, float, float, float, float) {}
void Editor::RenderMapGhost(Scene&) {}
void Editor::DrawMapInventory(Scene&) {}
#endif
