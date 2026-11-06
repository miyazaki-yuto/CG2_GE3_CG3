#include "AssetCustomizationService.h"
#include "GameObject.h"
#include "Scene.h"
#include "VisualScriptEditor.h"
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include <algorithm>
void VisualScriptEditor::DrawCustomizationBar(VisualScriptComponent &component) {
    const bool locked =
        executionLocked_ || (component.GetOwner() && component.GetOwner()->GetScene() &&
                             component.GetOwner()->GetScene()->IsRuntimeUpdateEnabled());
    if (!component.CustomizationJson().empty()) {
        ImGui::TextWrapped("元: %s / 編集対象: このオブジェクト用の改造",
                           AssetCustomizationService::Origin(component).c_str());
        if (ImGui::Button("元と比較###CompareCustomization"))
            customizationCompare_ = !customizationCompare_;
        ImGui::SameLine();
        ImGui::BeginDisabled(locked);
        if (ImGui::Button("ノードの変更を戻す###ResetCustomization")) {
            const auto before = component.GetGraph();
            if (AssetCustomizationService::Reset(component, status_)) {
                PushUndo(before);
                NavigateGraph("main");
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("改造版を保存###SaveCustomization"))
            customizationSave_ = true;
        ImGui::EndDisabled();
        if (customizationCompare_) {
            ImGui::BeginChild("CustomizationDiff", {0, 100}, true);
            const auto changes = AssetCustomizationService::Differences(component);
            for (const auto &change : changes)
                ImGui::TextWrapped("%s", change.message.c_str());
            if (changes.empty())
                ImGui::TextDisabled("ノードの変更はありません。");
            ImGui::EndChild();
        }
    }
    if (publishNode_) {
        ImGui::OpenPopup("設定として公開###PublishSetting");
        publishNode_ = std::exchange(publishNode_, 0);
    }
    if (ImGui::BeginPopupModal("設定として公開###PublishSetting", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("表示名", publishName_.data(), publishName_.size());
        ImGui::InputText("説明", publishDescription_.data(), publishDescription_.size());
        ImGui::Checkbox("範囲を制限", &publishMetadata_.hasRange);
        if (publishMetadata_.hasRange) {
            ImGui::InputFloat("最小値", &publishMetadata_.minimum);
            ImGui::InputFloat("最大値", &publishMetadata_.maximum);
        }
        ImGui::InputFloat("刻み", &publishMetadata_.step);
        ImGui::BeginDisabled(locked);
        if (ImGui::Button("公開###ApplyPublishedSetting")) {
            const auto before = component.GetGraph();
            publishMetadata_.description = publishDescription_.data();
            if (AssetCustomizationService::Publish(
                    component.GetGraph(), publishGraph_, publishTarget_, publishField_,
                    publishName_.data(), status_, publishMetadata_)) {
                PushUndo(before);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("キャンセル"))
            ImGui::CloseCurrentPopup();
        if (!status_.empty())
            ImGui::TextWrapped("%s", status_.c_str());
        ImGui::EndPopup();
    }
}
#endif
