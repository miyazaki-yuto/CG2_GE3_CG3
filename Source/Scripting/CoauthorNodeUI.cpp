#include "CoauthorNodeUI.h"
#include "AssetManager.h"
#include "CoauthorData.h"
#include "GameObject.h"
#include "Scene.h"
#include "VisualScriptComponent.h"
#include <algorithm>
#include <array>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
bool CoauthorNodeUI::Draw(VisualScriptComponent &component,
                          VisualScriptGraph &graph, VisualScriptNode &node,
                          float width, const std::function<void(float)> &cursor,
                          std::string &request, std::string &error) {
#ifdef USE_IMGUI
  using namespace VisualScriptJson;
  using N = VisualScriptNodeType;
  bool changed = false;
  float y = 0;
  if (node.type == N::ExplainCondition) {
    std::array<char, 1024> text{};
    std::copy_n(node.stringValue.data(),
                (std::min)(node.stringValue.size(), text.size() - 1),
                text.data());
    cursor(y);
    ImGui::SetNextItemWidth(width);
    if (ImGui::InputText("説明###ReasonText", text.data(), text.size())) {
      node.stringValue = text.data();
      changed = true;
    }
    cursor(32);
    ImGui::TextWrapped(
        "実際の条件と比較値を記録します。理由表示のための再計算は行いません。");
    return changed;
  }
  auto *assets = component.GetAssetManager();
  cursor(y);
  ImGui::SetNextItemWidth(width);
  const auto *record = assets ? assets->FindAsset(node.eventAsset) : nullptr;
  if (ImGui::BeginCombo("共通イベント",
                        record ? record->filePath.c_str() : "定義を選択")) {
    if (assets)
      for (const auto &event : assets->GetAssets(AssetType::Event))
        if (ImGui::Selectable(event.filePath.c_str(),
                              event.guid == node.eventAsset)) {
          Coauthor::Json data;
          Coauthor::EventDefinition d;
          if (Coauthor::Load(*assets, event.guid, "Event", data, error) &&
              Coauthor::Read(data, d, error)) {
            node.eventAsset = event.guid;
            Coauthor::RefreshEventPins(graph, node.id, d);
            changed = true;
          }
        }
    ImGui::EndCombo();
  }
  y += 32;
  if (assets && ImGui::BeginDragDropTarget()) {
    if (const auto *payload = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID"))
      if (payload->DataSize > 1 && payload->DataSize < 256 &&
          static_cast<const char *>(payload->Data)[payload->DataSize - 1] ==
              0) {
        const std::string guid(static_cast<const char *>(payload->Data));
        const auto *info = assets->FindAsset(guid);
        if (info && info->type == AssetType::Event) {
          Coauthor::Json data;
          Coauthor::EventDefinition d;
          if (Coauthor::Load(*assets, guid, "Event", data, error) &&
              Coauthor::Read(data, d, error)) {
            node.eventAsset = guid;
            Coauthor::RefreshEventPins(graph, node.id, d);
            changed = true;
          }
        }
      }
    ImGui::EndDragDropTarget();
  }
  cursor(y);
  if (ImGui::SmallButton("定義を編集"))
    request = node.eventAsset;
  ImGui::SameLine();
  const bool refresh = ImGui::SmallButton("項目を更新");
  y += 28;
  Coauthor::Json data;
  Coauthor::EventDefinition d;
  if (!assets ||
      !Coauthor::Load(*assets, node.eventAsset, "Event", data, error) ||
      !Coauthor::Read(data, d, error)) {
    cursor(y);
    ImGui::TextWrapped("設定が必要: %s", error.c_str());
    return changed;
  }
  if (refresh) {
    Coauthor::RefreshEventPins(graph, node.id, d);
    changed = true;
  }
  cursor(y);
  ImGui::TextWrapped("%s", d.description.c_str());
  y += 48;
  if (!node.stringValue.empty()) {
    cursor(y);
    ImGui::TextWrapped("%s", node.stringValue.c_str());
    y += 48;
  }
  for (size_t i = 0; i < d.fields.size(); ++i) {
    const auto &field = d.fields[i];
    cursor(y);
    ImGui::PushID(field.id.c_str());
    ImGui::Text("%s%s", field.name.c_str(), field.required ? " *" : "");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", field.description.c_str());
    y += 22;
    cursor(y);
    if (node.type == N::EventTyped) {
      ImGui::TextDisabled("%s",
                          VisualScriptGraph::GetValueTypeName(field.type));
      y += 26;
      ImGui::PopID();
      continue;
    }
    const auto port =
        std::find_if(node.functionInputs.begin(), node.functionInputs.end(),
                     [&](const auto &p) { return p.id == field.id; });
    if (port != node.functionInputs.end() &&
        graph.FindInputLink(
            node.id,
            2 + static_cast<int>(port - node.functionInputs.begin()))) {
      ImGui::TextDisabled("接続した値を使用");
      y += 26;
      ImGui::PopID();
      continue;
    }
    auto value = field.initial;
    const auto saved = node.eventValues.find(field.id);
    if (saved != node.eventValues.end())
      if (!VisualScriptParameters::ReadValue(field.type, saved->second, value,
                                             error)) {
        ImGui::TextWrapped("未適用: %s", error.c_str());
        y += 40;
        cursor(y);
      }
    bool edit = false;
    ImGui::SetNextItemWidth(width);
    if (field.type == VisualScriptValueType::Float)
      edit = ImGui::DragFloat("###Value", &value.number, .1f);
    else if (field.type == VisualScriptValueType::Boolean)
      edit = ImGui::Checkbox("値###Value", &value.boolean);
    else if (field.type == VisualScriptValueType::Vector3)
      edit = ImGui::DragFloat3("###Value", &value.vector.x, .1f);
    else {
      auto *scene =
          component.GetOwner() ? component.GetOwner()->GetScene() : nullptr;
      auto *target = scene ? scene->FindGameObject(value.objectId) : nullptr;
      if (ImGui::BeginCombo("###Value",
                            target ? target->GetName().c_str() : "未設定")) {
        if (ImGui::Selectable("未設定", value.objectId == 0)) {
          value.objectId = 0;
          edit = true;
        }
        if (scene)
          for (const auto &o : scene->GetGameObjects())
            if (ImGui::Selectable(
                    (o->GetName() + "###" + std::to_string(o->GetId())).c_str(),
                    o.get() == target)) {
              value.objectId = o->GetId();
              edit = true;
            }
        ImGui::EndCombo();
      }
    }
    if (edit) {
      node.eventValues[field.id] = VisualScriptParameters::ValueJson(value);
      changed = true;
    }
    y += 30;
    if (field.required && saved == node.eventValues.end()) {
      cursor(y);
      if (ImGui::SmallButton("初期値で設定")) {
        node.eventValues[field.id] =
            VisualScriptParameters::ValueJson(field.initial);
        changed = true;
      }
      y += 28;
    }
    ImGui::PopID();
  }
  for (const auto &[id, value] : node.eventValues) {
    (void)value;
    if (std::none_of(d.fields.begin(), d.fields.end(),
                     [&](const auto &f) { return f.id == id; })) {
      cursor(y);
      ImGui::TextWrapped("未適用の項目を保持: %s", id.c_str());
      y += 30;
    }
  }
  return changed;
#else
  (void)component;
  (void)graph;
  (void)node;
  (void)width;
  (void)cursor;
  (void)request;
  (void)error;
  return false;
#endif
}
