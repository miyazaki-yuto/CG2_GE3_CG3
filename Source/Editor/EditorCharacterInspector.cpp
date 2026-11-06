#include "NodeControlTemplates.h"
#include "Editor.h"
#include "ControllerSettingsUI.h"
#include "CharacterMotorComponent.h"
#include "PlayerCameraRig.h"
#include "Scene.h"
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
void Editor::TrackControllerEdit(Component& component, bool changed,
                                 const std::function<void()>& before,
                                 const std::function<void()>& after) {
    if (isPlaying_ || component.GetOwner()->GetScene()->HasPendingDebugFrame())
        return;
    auto& scene = *component.GetOwner()->GetScene();
    if (controllerBeforeSnapshot_.empty() && (ImGui::IsItemActivated() || changed)) {
        before();
        CaptureSceneSnapshot(scene, controllerBeforeSnapshot_);
        after();
        controllerSelection_ = selectedGameObjectId_;
    }
    if (!controllerBeforeSnapshot_.empty() &&
        (ImGui::IsItemDeactivatedAfterEdit() || (!ImGui::IsAnyItemActive() && changed))) {
        CommitHistory(scene, "操作設定を変更", std::move(controllerBeforeSnapshot_),
                      controllerSelection_);
        controllerBeforeSnapshot_.clear();
    }
}
void Editor::DrawNodeControlMigration(CharacterMotorComponent& motor){
 auto* owner=motor.GetOwner();if(!owner||!assetManager_)return;auto& scene=*owner->GetScene();
 ImGui::BeginDisabled(isPlaying_||scene.HasPendingDebugFrame());
 if(ImGui::Button("ノード実装への変換を確認")){ControlMigrationPlan p;if(NodeControlTemplates::Preview(*owner,*assetManager_,p,lastMessage_)){nodeControlMigrationGraph_=p.graph.ToJson();nodeControlMigrationRevision_=p.revision;nodeControlMigrationChanges_=p.changes;nodeControlMigrationOwner_=p.owner;ImGui::OpenPopup("操作をノード実装へ変換");}}
 if(ImGui::BeginPopupModal("操作をノード実装へ変換",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
  for(const auto& c:nodeControlMigrationChanges_)ImGui::TextWrapped("%s",c.c_str());
  if(ImGui::Button("この配置を変換する")){ControlMigrationPlan p;p.valid=true;p.owner=nodeControlMigrationOwner_;p.revision=nodeControlMigrationRevision_;std::string before;if(p.graph.LoadFromJson(nodeControlMigrationGraph_,lastMessage_)&&CaptureSceneSnapshot(scene,before)&&NodeControlTemplates::Commit(*owner,p,lastMessage_)){CommitHistory(scene,"操作をノード実装へ変換",std::move(before),selectedGameObjectId_);lastMessage_="この配置をノード実装へ変換しました。元の共有ファイルは保持しています。";ImGui::CloseCurrentPopup();}}
  ImGui::SameLine();if(ImGui::Button("キャンセル"))ImGui::CloseCurrentPopup();ImGui::EndPopup();
 }
 ImGui::EndDisabled();
}
void Editor::DrawCharacterMotorInspector(CharacterMotorComponent& motor) {
    if(motor.graphDriven){ImGui::TextWrapped("ノード制御モード：操作の設定は下のVisual Script公開変数で変更します。移動・ジャンプ・イベントの内部処理は各処理ノードをダブルクリックして開けます。");const auto& s=motor.GetState();ImGui::Text("接地:%s / ダッシュ:%s / 速度:%.2f",s.grounded?"はい":"いいえ",s.dashing?"はい":"いいえ",s.speed);return;}
    DrawNodeControlMigration(motor);

    const auto initial = motor.settings;
    const auto ref = motor.referenceId;
    auto& scene = *motor.GetOwner()->GetScene();
    const auto record = [&](bool changed, const char* field) {
        const auto current = motor.settings;
        const auto currentRef = motor.referenceId;
        TrackControllerEdit(
            motor, changed,
            [&] {
                motor.settings = initial;
                motor.referenceId = ref;
            },
            [&] {
                motor.settings = current;
                motor.referenceId = currentRef;
            });
        DrawPrefabPropertyActions(*motor.GetOwner(), motor.GetPrefabComponentId(),
                                  std::string("settings/") + field);
    };
    ImGui::BeginDisabled(isPlaying_ || scene.HasPendingDebugFrame());
    for (const auto* category : {"移動", "ジャンプ", "ダッシュ", "当たり判定"})
        if (ImGui::CollapsingHeader(category, ImGuiTreeNodeFlags_DefaultOpen))
            ControllerSettingsUI::Motor(motor.settings, category, record);
    ControllerSettingsUI::Object(scene, "基準オブジェクト###MotorReferenceObject",
                                 motor.referenceId, [&](bool changed, const char*) {
                                     const auto current = motor.referenceId;
                                     const auto config = motor.settings;
                                     TrackControllerEdit(
                                         motor, changed,
                                         [&] {
                                             motor.settings = initial;
                                             motor.referenceId = ref;
                                         },
                                         [&] {
                                             motor.settings = config;
                                             motor.referenceId = current;
                                         });
                                 });
    ImGui::EndDisabled();
    const auto& s = motor.GetState();
    ImGui::Text("接地: %s / ダッシュ: %s / 速度: %.2f / 待ち: %.2f", s.grounded ? "はい" : "いいえ",
                s.dashing ? "はい" : "いいえ", s.speed, s.cooldown);
    if (!motor.GetLastError().empty())
        ImGui::TextWrapped("%s", motor.GetLastError().c_str());
}
void Editor::DrawPlayerCameraRigInspector(PlayerCameraRig& rig) {
    const auto initial = rig.settings;
    const auto target = rig.targetId, camera = rig.cameraId, visual = rig.visualId;
    auto& scene = *rig.GetOwner()->GetScene();
    const auto record = [&](bool changed, const char* field) {
        const auto current = rig.settings;
        const auto t = rig.targetId, c = rig.cameraId, v = rig.visualId;
        TrackControllerEdit(
            rig, changed,
            [&] {
                rig.settings = initial;
                rig.targetId = target;
                rig.cameraId = camera;
                rig.visualId = visual;
            },
            [&] {
                rig.settings = current;
                rig.targetId = t;
                rig.cameraId = c;
                rig.visualId = v;
            });
        if (std::string(field).find("###") == std::string::npos)
            DrawPrefabPropertyActions(*rig.GetOwner(), rig.GetPrefabComponentId(),
                                      std::string("settings/") + field);
    };
    ImGui::BeginDisabled(isPlaying_ || scene.HasPendingDebugFrame());
    const auto* motor=rig.GetOwner()->GetComponent<CharacterMotorComponent>();
    const bool nodeDriven=motor&&motor->graphDriven;
    if(nodeDriven)ImGui::TextWrapped("視点と追従はVisual Scriptの公開設定と内部グラフで編集します。ここでは付属オブジェクトの対応先を指定します。");
    else ControllerSettingsUI::Camera(rig.settings, record);
    if(!nodeDriven)ControllerSettingsUI::Object(scene, "追従先###RigTarget", rig.targetId, record);
    ControllerSettingsUI::Object(scene, "カメラ###RigCamera", rig.cameraId, record);
    ControllerSettingsUI::Object(scene, "一人称で隠す外見###RigVisual", rig.visualId, record);
    ImGui::EndDisabled();
    ImGui::TextDisabled("障害物判定は中央と周辺のレイを使います。");
}
#endif
