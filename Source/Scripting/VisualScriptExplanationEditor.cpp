#include "GameObject.h"
#include "Scene.h"
#include "VisualScriptEditor.h"
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
void VisualScriptEditor::DrawExplanations(VisualScriptComponent &component) {
  if (!ImGui::CollapsingHeader("動かなかった理由・判定結果###ExecutionReasons"))
    return;
  const auto *owner = component.GetOwner();
  const auto *scene = owner ? owner->GetScene() : nullptr;
  const auto frame = scene && scene->GetGameSession()
                         ? scene->GetGameSession()->GetRuntimeFrame()
                         : 0;
  if (!component.GetLastError().empty())
    ImGui::TextWrapped("設定不足／実行エラー: %s",
                       component.GetLastError().c_str());
  if (component.PendingWaits())
    ImGui::Text("待機中: %zu件", component.PendingWaits());
  std::set<std::pair<std::string, int>> evaluated;
  ImGui::BeginChild("ReasonRecords", {0, 180}, true);
  for (const auto &[key, reason] : component.GetExplanations()) {
    (void)key;
    evaluated.insert({reason.graph, reason.node});
    ImGui::PushID(static_cast<int>(reason.call));
    ImGui::PushID(reason.node);
    ImGui::TextWrapped("%s: %s%s", reason.label.c_str(), reason.state.c_str(),
                       frame && reason.frame != frame ? "（前回の記録）" : "");
    ImGui::TextDisabled("frame %llu / 呼出 %llu / 実行 %llu",
                        static_cast<unsigned long long>(reason.frame),
                        static_cast<unsigned long long>(reason.call),
                        static_cast<unsigned long long>(reason.invocation));
    if (!reason.detail.empty())
      ImGui::TextWrapped("%s", reason.detail.c_str());
    for (const auto &value : reason.operands)
      ImGui::Text("比較 #%d: %.3f / %.3f → %s", value.node, value.left,
                  value.right, value.result ? "true" : "false");
    for (const auto &used : reason.values)
      ImGui::TextWrapped(
          "使用値 #%d / 入力%d: %s", used.node, used.pin,
          VisualScriptJson::Dump(VisualScriptParameters::ValueJson(used.value))
              .c_str());
    if (ImGui::SmallButton("条件のノードへ移動"))
      NavigateGraph(reason.graph, reason.node);
    ImGui::PopID();
    ImGui::PopID();
  }
  const auto missing = [&](const VisualScriptGraph &graph) {
    for (const auto &node : graph.GetNodes())
      if (node.type == VisualScriptNodeType::ExplainCondition &&
          !evaluated.contains({graph.GetGraphId(), node.id})) {
        ImGui::TextWrapped(component.PendingWaits() ? "待機中／未評価: %s"
                                                    : "未評価: %s",
                           node.stringValue.empty() ? node.name.c_str()
                                                    : node.stringValue.c_str());
        ImGui::PushID(node.authoringId.c_str());
        if (ImGui::SmallButton("ノードへ移動"))
          NavigateGraph(graph.GetGraphId(), node.id);
        ImGui::PopID();
      }
  };
  missing(component.GetGraph());
  for (const auto &d : component.GetGraph().GetBehaviors())
    missing(d.graph);
  ImGui::EndChild();
  if (scene)
    for (const auto &event : scene->TypedDeliveries())
      if (event.target == (owner ? owner->GetId() : 0) ||
          event.sender == (owner ? owner->GetId() : 0))
        ImGui::TextWrapped("イベント #%llu: %s %s",
                           static_cast<unsigned long long>(event.request),
                           event.state.c_str(), event.reason.c_str());
}
#endif
