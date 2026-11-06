#include "CoauthorEditor.h"
#include "AssetCatalog.h"
#include "AssetGuideComponent.h"
#include "AssetManager.h"
#include "AssetTestSession.h"
#include "CameraComponent.h"
#include "CharacterMotorComponent.h"
#include "CoauthorAssetService.h"
#include "DirectXCommon.h"
#include "Editor.h"
#include "GameObject.h"
#include "Graphics.h"
#include "Scene.h"
#include "SettingBindingService.h"
#include "Source/Rendering/PostEffectPlayer.h"
#include "StarterPackageService.h"
#include "TextureManager.h"
#include "TransformComponent.h"
#include <algorithm>
#include <array>
#include <functional>
using namespace VisualScriptJson;
struct CoauthorEditor::State {
  std::string guid, baseline, error, reviewGuid, guideGuid;
  Coauthor::Json document;
  CoauthorAssetService::Review review;
  AssetUsageIndex usage;
  double nextUsage = 0;
  bool reviewOpen = false, show = true, tuning = false;
  Scene *world = nullptr;
  uint64_t generation = 0;
  uint64_t root = 0;
  std::map<std::string, Coauthor::Json> pending;
  SettingBindingService::Plan plan;
  std::array<char, 1024> path{};
  std::array<char, 131072> json{};
  StarterPackageService::Plan starter;
  int starterKind = 0;
  std::array<char, 1024> starterFolder{};
  Graphics *featureGraphics = nullptr;
  ~State() {
    test.Stop();
    if (featureGraphics && !feature.empty()) {
      std::string ignored;
      featureGraphics->Renderer().RemoveFeature(feature, ignored);
    }
  }
  AssetTestSession test;
  std::shared_ptr<Rendering::RenderTexture> image;
  float yaw = .5f, pitch = .3f, distance = 9;
  std::string feature;
};
void CoauthorEditor::Reset() {
  if (state_) {
    state_->test.Stop();
    if (state_->featureGraphics && !state_->feature.empty()) {
      std::string ignored;
      state_->featureGraphics->Renderer().RemoveFeature(state_->feature,
                                                        ignored);
    }
    state_->feature.clear();
    state_->image.reset();
    state_->pending.clear();
    state_->plan = {};
    state_->root = 0;
  }
}
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
namespace {
void Buffer(auto &b, const std::string &s) {
  b.fill(0);
  std::copy_n(s.data(), (std::min)(s.size(), b.size() - 1), b.data());
}
bool Text(const char *label, std::string &s) {
  std::array<char, 8193> b{};
  Buffer(b, s);
  if (!ImGui::InputText(label, b.data(), b.size()))
    return false;
  s = b.data();
  return true;
}
bool Picker(AssetManager &assets, AssetType type, const char *label,
            std::string &guid) {
  bool changed = false;
  const auto *record = assets.FindAsset(guid);
  if (ImGui::BeginCombo(
          label,
          record
              ? AssetPaths::From(record->filePath).filename().string().c_str()
              : "未設定")) {
    if (ImGui::Selectable("なし", guid.empty())) {
      guid.clear();
      changed = true;
    }
    for (const auto &a : assets.GetAssets(type))
      if (ImGui::Selectable(a.filePath.c_str(), guid == a.guid)) {
        guid = a.guid;
        changed = true;
      }
    ImGui::EndCombo();
  }
  if (ImGui::BeginDragDropTarget()) {
    if (const auto *p = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID")) {
      if (p->DataSize > 1 && p->DataSize < 256 &&
          static_cast<const char *>(p->Data)[p->DataSize - 1] == 0) {
        const std::string id(static_cast<const char *>(p->Data));
        if (auto *a = assets.FindAsset(id); a && a->type == type) {
          guid = id;
          changed = true;
        }
      }
    }
    ImGui::EndDragDropTarget();
  }
  return changed;
}
bool Widget(Scene &scene, const Coauthor::GuideField &field,
            Coauthor::Json &value) {
  const auto label =
      field.label + (field.unit.empty() ? "" : " (" + field.unit + ")");
  bool changed = false;
  if (field.target.type == "Float" && value.type == JsonValue::Type::Number) {
    float v = static_cast<float>(value.number);
    changed = ImGui::DragFloat(label.c_str(), &v, field.step,
                               field.hasRange ? field.minimum : 0,
                               field.hasRange ? field.maximum : 0, "%.4g");
    if (changed)
      value = Number(v);
  } else if (field.target.type == "Boolean" &&
             value.type == JsonValue::Type::Boolean) {
    bool v = value.boolean;
    changed = ImGui::Checkbox(label.c_str(), &v);
    if (changed)
      value = Boolean(v);
  } else if (field.target.type == "Vector3" &&
             value.type == JsonValue::Type::Array && value.array.size() == 3) {
    float v[3];
    for (int i = 0; i < 3; ++i)
      v[i] = static_cast<float>(value.array[i].number);
    changed = ImGui::DragFloat3(label.c_str(), v, field.step);
    if (changed)
      for (int i = 0; i < 3; ++i)
        value.array[i] = Number(v[i]);
  } else if (field.target.type == "GameObject") {
    VisualScriptParameterValue reference;
    std::string ignored;
    VisualScriptParameters::ReadValue(VisualScriptValueType::GameObject, value,
                                      reference, ignored);
    const auto id = reference.objectId;
    auto *object = scene.FindGameObject(id);
    if (ImGui::BeginCombo(label.c_str(),
                          object ? object->GetName().c_str() : "対象を選択")) {
      if (ImGui::Selectable("なし", id == 0)) {
        value = VisualScriptParameters::ValueJson(
            VisualScriptParameterValue::Object(0));
        changed = true;
      }
      for (const auto &o : scene.GetGameObjects())
        if (ImGui::Selectable(
                (o->GetName() + "##" + std::to_string(o->GetId())).c_str(),
                id == o->GetId())) {
          value = VisualScriptParameters::ValueJson(
              VisualScriptParameterValue::Object(o->GetId()));
          changed = true;
        }
      ImGui::EndCombo();
    }
  } else if (field.target.type == "Asset" && scene.GetAssetManager()) {
    auto guid = value.string;
    for (int type = 0; type <= static_cast<int>(AssetType::TuningPreset);
         ++type) {
      if (!scene.GetAssetManager()
               ->GetAssets(static_cast<AssetType>(type))
               .empty()) {
        if (Picker(*scene.GetAssetManager(), static_cast<AssetType>(type),
                   (label + " / " +
                    AssetManager::TypeName(static_cast<AssetType>(type)))
                       .c_str(),
                   guid)) {
          value = String(guid);
          changed = true;
        }
      }
    }
  } else
    ImGui::TextWrapped("%s: この型は内部の処理またはJSONで編集してください。",
                       label.c_str());
  if (ImGui::IsItemHovered() && !field.description.empty())
    ImGui::SetTooltip("%s", field.description.c_str());
  return changed;
}
class TestFeature final : public Rendering::IRenderFeature {
public:
  AssetTestSession *session = nullptr;
  std::string id;
  Rendering::FeatureDescription Describe() const override {
    return {id, "アセット独立テスト", false, {}};
  }
  bool EditorPreviewOnly() const override { return true; }
  bool IsScreenEffect() const override { return true; }
  void Build(Rendering::RenderDevice &, Rendering::RenderGraph &graph,
             Rendering::RenderView &view,
             const Rendering::FeatureSettings &) override {
    auto *scene = session ? session->World() : nullptr;
    if (!scene)
      return;
    auto kind = view.kind;
    auto *old = view.camera;
    view.kind = Rendering::RenderView::Kind::Game;
    for (const auto &o : scene->GetGameObjects())
      if (auto *camera = o->GetComponent<CameraComponent>()) {
        view.camera = camera;
        break;
      }
    scene->PostEffects().Build(graph, view);
    view.kind = kind;
    view.camera = old;
  }
};
} // namespace
void CoauthorEditor::Open(Editor &editor, const std::string &guid) {
  if (!state_)
    state_ = std::make_shared<State>();
  auto &s = *state_;
  const auto *asset =
      editor.assetManager_ ? editor.assetManager_->FindAsset(guid) : nullptr;
  if (!asset)
    return;
  std::string text;
  if (!VisualScriptAuthoring::ReadText(asset->filePath, text, s.error))
    return;
  try {
    s.document = Coauthor::Parse(text);
    s.baseline = text;
    s.guid = guid;
    Buffer(s.path, asset->filePath);
    Buffer(s.json, Dump(s.document));
    s.show = true;
    s.reviewOpen = false;
  } catch (const std::exception &e) {
    s.error = e.what();
  }
}
void CoauthorEditor::Inspector(Editor &editor, Scene &scene,
                               GameObject &selected) {
  if (!state_)
    state_ = std::make_shared<State>();
  auto &s = *state_;
  if (s.world != &scene || s.generation != scene.GetEditGeneration()) {
    Reset();
    s.world = &scene;
    s.generation = scene.GetEditGeneration();
  }
  GameObject *root = &selected;
  while (root && !root->GetComponent<AssetGuideComponent>())
    root = root->GetParent();
  if (!root)
    root = &selected;
  if (!ImGui::CollapsingHeader("設定ガイド・操作感###AssetGuide",
                               ImGuiTreeNodeFlags_DefaultOpen))
    return;
  const bool locked =
      editor.isPlaying_ || scene.HasPendingDebugFrame() || s.test.IsOpen();
  ImGui::BeginDisabled(locked);
  auto *component = root->GetComponent<AssetGuideComponent>();
  std::string guid = component ? component->guideGuid : "";
  if (editor.assetManager_ &&
      Picker(*editor.assetManager_, AssetType::AssetGuide, "設定ガイド",
             guid)) {
    std::string before;
    if (editor.CaptureSceneSnapshot(scene, before)) {
      if (!component)
        component = root->AddComponent<AssetGuideComponent>();
      component->guideGuid = guid;
      editor.CommitHistory(scene, "ガイドを割り当て", std::move(before),
                           root->GetId());
    }
  }
  if (ImGui::Button("公開設定からガイドを作成")) {
    std::string before;
    Coauthor::Guide guide;
    std::map<std::string, std::string> roles;
    if (editor.CaptureSceneSnapshot(scene, before) &&
        SettingBindingService::Describe(*root, guide, roles, s.error)) {
      if (!component)
        component = root->AddComponent<AssetGuideComponent>();
      component->roles = roles;
      s.document = Coauthor::Write(guide);
      s.guid.clear();
      s.baseline.clear();
      s.root = root->GetId();
      s.show = true;
      Buffer(s.path, AssetPaths::Text(
                         AssetPaths::From(
                             editor.assetManager_->GetAssetRootDirectory()) /
                         "Guides" / (root->GetName() + ".assetguide.json")));
      Buffer(s.json, Dump(s.document));
      editor.CommitHistory(scene, "ガイドの役割を準備", std::move(before),
                           root->GetId());
    }
  }
  ImGui::EndDisabled();
  if (!component || component->guideGuid.empty())
    return;
  Coauthor::Json json;
  Coauthor::Guide guide;
  if (!Coauthor::Load(*editor.assetManager_, component->guideGuid, "AssetGuide",
                      json, s.error) ||
      !Coauthor::Read(json, guide, s.error)) {
    ImGui::TextWrapped("設定不足: %s", s.error.c_str());
    return;
  }
  if (s.root != root->GetId() || s.guideGuid != component->guideGuid) {
    s.root = root->GetId();
    s.guideGuid = component->guideGuid;
    s.pending.clear();
    s.plan = {};
  }
  ImGui::TextUnformatted(guide.name.c_str());
  ImGui::TextWrapped("%s", guide.description.c_str());
  ImGui::TextDisabled("適用先: %s（選択した配置だけ）",
                      root->GetName().c_str());
  ImGui::BeginDisabled(locked);
  if (ImGui::SmallButton("ガイドを編集"))
    Open(editor, component->guideGuid);
  ImGui::SameLine();
  if (ImGui::SmallButton("調整画面")) {
    s.tuning = true;
    s.show = true;
  }
  for (const auto &required : guide.requirements) {
    std::string error;
    bool present =
        SettingBindingService::HasRequirement(*root, required, error);
    ImGui::TextWrapped("%s %s", present ? "✓" : "！",
                       required.description.empty()
                           ? required.component.c_str()
                           : required.description.c_str());
    if (!present) {
      if (ImGui::SmallButton(("不足分を追加##" + required.id).c_str())) {
        std::string before;
        if (editor.CaptureSceneSnapshot(scene, before) &&
            SettingBindingService::AddRequirements(*root, guide.requirements,
                                                   s.error))
          editor.CommitHistory(scene, "必要なコンポーネントを追加",
                               std::move(before), root->GetId());
      }
      ImGui::TextDisabled("%s", error.c_str());
    }
  }
  for (const auto &f : guide.fields) {
    ImGui::PushID(f.id.c_str());
    SettingBindingService::Value current;
    std::string error;
    if (!SettingBindingService::Get(*root, f.target, current, error)) {
      ImGui::TextWrapped("設定不足: %s — %s", f.label.c_str(), error.c_str());
      ImGui::PopID();
      continue;
    }
    auto value = s.pending.contains(f.id) ? s.pending.at(f.id) : current.data;
    if (Widget(scene, f, value)) {
      s.pending[f.id] = value;
      s.plan = {};
    }
    if (f.required &&
        (value.type == JsonValue::Type::Null ||
         (value.type == JsonValue::Type::String && value.string == "0")))
      ImGui::TextDisabled("！必要な対象を指定してください。");
    ImGui::TextDisabled("%s%s", current.source.c_str(),
                        s.pending.contains(f.id) ? " / 未適用" : "");
    if (current.overridden && ImGui::SmallButton("継承値へ戻す")) {
      std::string before;
      if (editor.CaptureSceneSnapshot(scene, before) &&
          SettingBindingService::Reset(*root, f.target, s.error)) {
        s.pending.erase(f.id);
        editor.CommitHistory(scene, "公開設定を復元", std::move(before),
                             root->GetId());
      }
    }
    if (f.recommended.type != JsonValue::Type::Null) {
      ImGui::SameLine();
      if (ImGui::SmallButton("おすすめを選ぶ")) {
        s.pending[f.id] = f.recommended;
        s.plan = {};
      }
    }
    if (!f.target.node.empty() && ImGui::SmallButton("内部のノードへ")) {
      if (auto *object = SettingBindingService::ResolveRole(
              *root, f.target.role, s.error)) {
        editor.selectedGameObjectId_ = object->GetId();
        editor.scriptAssets_.Close();
        editor.visualScriptEditor_.FocusAuthoringNode(f.target.graph,
                                                      f.target.node);
        editor.focusScriptAssetRequested_ = true;
      }
    }
    ImGui::PopID();
  }
  if (ImGui::Button("変更を確認")) {
    std::vector<std::pair<Coauthor::GuideField, Coauthor::Json>> values;
    for (const auto &f : guide.fields)
      if (s.pending.contains(f.id))
        values.push_back({f, s.pending.at(f.id)});
    SettingBindingService::Preview(*root, values, s.plan, s.error);
  }
  if (s.plan.valid) {
    for (const auto &change : s.plan.changes)
      ImGui::TextWrapped("%s: %s → %s", change.label.c_str(),
                         Dump(change.before).c_str(),
                         Dump(change.after).c_str());
    if (ImGui::Button("この個体へまとめて適用（Undo 1回）")) {
      std::string before;
      if (editor.CaptureSceneSnapshot(scene, before) &&
          SettingBindingService::Apply(*root, s.plan, s.error)) {
        editor.CommitHistory(scene, "ガイドの設定を適用", std::move(before),
                             root->GetId());
        s.pending.clear();
        s.plan = {};
      }
    }
  }
  if (ImGui::Button("このアセットだけテスト")) {
    s.test.Open(*root, guide, s.error);
    s.show = true;
  }
  for (const auto &lesson : guide.lessons.array) {
    const auto label = Coauthor::Text(lesson, "name", "操作の説明");
    ImGui::TextWrapped("%s", Coauthor::Text(lesson, "description").c_str());
    if (ImGui::SmallButton(label.c_str())) {
      const auto role = Coauthor::Text(lesson, "role", "self");
      if (auto *object =
              SettingBindingService::ResolveRole(*root, role, s.error)) {
        editor.selectedGameObjectId_ = object->GetId();
        editor.scriptAssets_.Close();
        editor.visualScriptEditor_.FocusAuthoringNode(
            Coauthor::Text(lesson, "graph", "main"),
            Coauthor::Text(lesson, "node"));
        editor.focusScriptAssetRequested_ = true;
      }
    }
  }
  if (ImGui::Button("自分用に改造して保存"))
    editor.RequestCustomizationSave(*root, root->GetId());
  ImGui::EndDisabled();
  if (!s.error.empty())
    ImGui::TextWrapped("%s", s.error.c_str());
}
void CoauthorEditor::Draw(Editor &editor, Scene &scene, bool locked) {
  if (!state_)
    state_ = std::make_shared<State>();
  auto &s = *state_;
  if (s.world != &scene || s.generation != scene.GetEditGeneration()) {
    Reset();
    s.world = &scene;
    s.generation = scene.GetEditGeneration();
  }
  auto *assets = editor.assetManager_;
  if (!assets)
    return;
  auto request = editor.visualScriptEditor_.TakeCommonAssetRequest();
  if (!request.empty())
    Open(editor, request);
  request = editor.scriptAssets_.TakeCommonAssetRequest();
  if (!request.empty())
    Open(editor, request);
  if (!s.show) {
    s.test.Stop();
    if (s.featureGraphics && !s.feature.empty()) {
      std::string ignored;
      s.featureGraphics->Renderer().RemoveFeature(s.feature, ignored);
    }
    s.feature.clear();
    s.image.reset();
    return;
  }
  if (auto *inspector = ImGui::FindWindowByName("インスペクター###Inspector");
      inspector && inspector->DockId)
    ImGui::SetNextWindowDockID(inspector->DockId, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize({650, 700}, ImGuiCond_FirstUseEver);
  if (ImGui::Begin("共同制作・ガイド###Coauthor", &s.show)) {
    ImGui::BeginDisabled(locked || s.test.IsOpen());
    if (ImGui::Button("共通イベントを作成")) {
      Coauthor::EventDefinition event;
      event.name = "新しいイベント";
      s.document = Coauthor::Write(event);
      s.guid.clear();
      s.baseline.clear();
      Buffer(s.path, AssetPaths::Text(
                         AssetPaths::From(assets->GetAssetRootDirectory()) /
                         "Events/New.event.json"));
      Buffer(s.json, Dump(s.document));
    }
    ImGui::SameLine();
    if (ImGui::Button("選択アセットの調整"))
      s.tuning = !s.tuning;
    ImGui::EndDisabled();
    if (s.tuning)
      if (auto *object = scene.FindGameObject(editor.selectedGameObjectId_))
        Inspector(editor, scene, *object);
    const auto format = s.document.Find("formatVersion")
                            ? std::string("CG2VisualScript")
                            : Coauthor::Text(s.document, "format");
    if (!format.empty()) {
      ImGui::TextDisabled("適用先: 共有アセット / %s",
                          s.guid.empty() ? "新規作成" : s.guid.c_str());
      ImGui::BeginDisabled(locked || s.test.IsOpen());
      auto name = Coauthor::Text(s.document, "name");
      auto description = Coauthor::Text(s.document, "description");
      if (format != "CG2VisualScript" && Text("名前", name))
        s.document.object["name"] = String(name);
      if (format != "CG2VisualScript" && Text("説明", description))
        s.document.object["description"] = String(description);
      if (format == "CG2Event" || format == "CG2AssetGuide") {
        auto &fields = s.document.object["fields"].array;
        for (size_t i = 0; i < fields.size(); ++i) {
          auto &f = fields[i];
          ImGui::PushID(static_cast<int>(i));
          auto title =
              Coauthor::Text(f, format == "CG2Event" ? "name" : "label");
          if (ImGui::TreeNode((title + "##field").c_str())) {
            auto desc = Coauthor::Text(f, "description");
            if (Text("表示名", title))
              f.object[format == "CG2Event" ? "name" : "label"] = String(title);
            if (Text("項目の説明", desc))
              f.object["description"] = String(desc);
            ImGui::TextDisabled("固定ID: %s", Coauthor::Text(f, "id").c_str());
            bool required = Coauthor::Flag(f, "required");
            if (ImGui::Checkbox("必須", &required))
              f.object["required"] = Boolean(required);
            if (format == "CG2Event") {
              auto type = Coauthor::Text(f, "type", "Float");
              if (ImGui::BeginCombo("型", type.c_str())) {
                for (const char *option :
                     {"Float", "Boolean", "Vector3", "GameObject"})
                  if (ImGui::Selectable(option, type == option)) {
                    f.object["type"] = String(option);
                    VisualScriptValueType t;
                    VisualScriptGraph::TryParseValueType(option, t);
                    VisualScriptParameterValue v;
                    v.type = t;
                    f.object["default"] = VisualScriptParameters::ValueJson(v);
                  }
                ImGui::EndCombo();
              }
              Coauthor::GuideField widget;
              widget.label = "既定値";
              widget.target.type = Coauthor::Text(f, "type");
              if (widget.target.type != "GameObject")
                Widget(scene, widget, f.object["default"]);
            } else {
              auto unit = Coauthor::Text(f, "unit"),
                   category = Coauthor::Text(f, "category");
              if (Text("単位", unit))
                f.object["unit"] = String(unit);
              if (Text("分類", category))
                f.object["category"] = String(category);
              bool range = Coauthor::Flag(f, "hasRange");
              if (ImGui::Checkbox("範囲を制限", &range))
                f.object["hasRange"] = Boolean(range);
              for (const char *key : {"minimum", "maximum", "step"}) {
                float v = Coauthor::Number(f, key);
                if (ImGui::DragFloat(key, &v, .01f))
                  f.object[key] = Number(v);
              }
              ImGui::TextWrapped("設定先: %s",
                                 Dump(f.object.at("target")).c_str());
            }
            ImGui::TreePop();
          }
          bool moved = false;
          if (i > 0 && ImGui::SmallButton("上へ")) {
            std::swap(fields[i], fields[i - 1]);
            moved = true;
          }
          ImGui::SameLine();
          if (i + 1 < fields.size() && ImGui::SmallButton("下へ")) {
            std::swap(fields[i], fields[i + 1]);
            moved = true;
          }
          ImGui::SameLine();
          if (ImGui::SmallButton("項目を削除")) {
            fields.erase(fields.begin() + i);
            moved = true;
          }
          ImGui::PopID();
          if (moved)
            break;
        }
        if (format == "CG2Event" && ImGui::Button("項目を追加")) {
          Coauthor::EventDefinition event;
          std::string error;
          if (Coauthor::Read(s.document, event, error)) {
            Coauthor::EventField field;
            field.id = VisualScriptParameters::NewId();
            field.name = "項目" + std::to_string(event.fields.size() + 1);
            field.initial = VisualScriptParameterValue::Float(0);
            event.fields.push_back(field);
            s.document = Coauthor::Write(event);
          }
        }
      }
      if (ImGui::Button("詳細JSONを表示"))
        Buffer(s.json, Dump(s.document));
      if (ImGui::InputTextMultiline("##AuthoringJson", s.json.data(),
                                    s.json.size(), {-1, 180},
                                    ImGuiInputTextFlags_AllowTabInput)) {
      }
      if (ImGui::Button("JSONの変更を検証して反映")) {
        try {
          const auto text = std::string(s.json.data());
          const char *type = format == "CG2AssetGuide" ? "AssetGuide"
                             : format == "CG2Event"    ? "Event"
                             : format == "CG2Starter"  ? "Starter"
                                                       : "TuningPreset";
          if (Coauthor::ValidateAsset(text, type, s.error))
            s.document = Coauthor::Parse(text);
        } catch (const std::exception &e) {
          s.error = e.what();
        }
      }
      ImGui::InputText("保存先", s.path.data(), s.path.size());
      if (ImGui::Button(s.guid.empty() ? "新規アセットを保存"
                                       : "変更と使用先を確認")) {
        if (s.guid.empty()) {
          std::string guid;
          if (CoauthorAssetService::Create(*assets, s.path.data(),
                                           Dump(s.document), guid, s.error)) {
            Open(editor, guid);
            editor.assetBrowser_.Refresh();
            if (format == "CG2AssetGuide")
              if (auto *root = scene.FindGameObject(s.root)) {
                std::string before;
                if (editor.CaptureSceneSnapshot(scene, before)) {
                  auto *c = root->GetComponent<AssetGuideComponent>();
                  if (!c)
                    c = root->AddComponent<AssetGuideComponent>();
                  c->guideGuid = guid;
                  editor.CommitHistory(scene, "新しいガイドを割り当て",
                                       std::move(before), root->GetId());
                }
              }
          }
        } else if (CoauthorAssetService::ReviewSave(*assets, s.guid, s.baseline,
                                                    Dump(s.document), s.review,
                                                    s.error)) {
          s.reviewOpen = true;
          s.reviewGuid = s.guid;
        }
      }
      if (!s.guid.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("外部から読み直す"))
          Open(editor, s.guid);
      }
      ImGui::EndDisabled();
    }
    if (ImGui::CollapsingHeader("公開設定プリセット")) {
      ImGui::BeginDisabled(locked);
      if (auto *root = scene.FindGameObject(s.root))
        if (auto *guide = root->GetComponent<AssetGuideComponent>()) {
          if (ImGui::Button("現在の設定をプリセット保存")) {
            Coauthor::Json json;
            Coauthor::Guide definition;
            if (Coauthor::Load(*assets, guide->guideGuid, "AssetGuide", json,
                               s.error) &&
                Coauthor::Read(json, definition, s.error)) {
              auto preset = Object(), values = Object();
              for (const auto &f : definition.fields)
                if (f.target.type != "GameObject") {
                  SettingBindingService::Value v;
                  if (SettingBindingService::Get(*root, f.target, v, s.error))
                    values.object[f.id] = v.data;
                }
              preset.object = {{"format", String("CG2TuningPreset")},
                               {"version", Number(1)},
                               {"name", String(root->GetName() + " 調整")},
                               {"guideGuid", String(guide->guideGuid)},
                               {"values", values}};
              s.document = preset;
              s.guid.clear();
              s.baseline.clear();
              Buffer(s.path,
                     AssetPaths::Text(
                         AssetPaths::From(assets->GetAssetRootDirectory()) /
                         "Presets" / (root->GetName() + ".tuning.json")));
              Buffer(s.json, Dump(preset));
            }
          }
          std::string preset;
          if (Picker(*assets, AssetType::TuningPreset, "読み込むプリセット",
                     preset) &&
              !preset.empty()) {
            Coauthor::Json json;
            if (Coauthor::Load(*assets, preset, "TuningPreset", json,
                               s.error)) {
              if (Coauthor::Text(json, "guideGuid") != guide->guideGuid)
                s.error = "別のガイドのプリセットです。固定IDが一致しません。";
              else {
                s.pending = json.object.at("values").object;
                s.plan = {};
                s.tuning = true;
              }
            }
          }
        }
      ImGui::EndDisabled();
    }
    if (ImGui::CollapsingHeader("共有変更のレビュー・使用先")) {
      Text("検索するアセットGUID", s.reviewGuid);
      ImGui::BeginDisabled(locked);
      VisualScriptComponent *sharedScript = editor.scriptAssets_.Active();
      if (!sharedScript)
        if (auto *o = scene.FindGameObject(editor.selectedGameObjectId_))
          sharedScript = o->GetComponent<VisualScriptComponent>();
      if (sharedScript && !sharedScript->GetScriptGuid().empty() &&
          ImGui::Button("開いているVisual Scriptを変更レビュー")) {
        auto state = sharedScript->CaptureAuthoringState();
        if (state.baselineKnown &&
            CoauthorAssetService::ReviewSave(
                *assets, state.guid, state.baselineFileText,
                state.graph.ToJson(), s.review, s.error)) {
          s.reviewOpen = true;
          s.reviewGuid = state.guid;
          s.nextUsage = 0;
        } else if (!state.baselineKnown)
          s.error = "編集開始時の内容がありません。共有ファイルを読み直してから"
                    "編集してください。";
      }
      ImGui::EndDisabled();
      if (ImGui::Button("未保存の内容を含め使用先を更新") ||
          ImGui::GetTime() >= s.nextUsage) {
        s.nextUsage = ImGui::GetTime() + 2;
        std::vector<AssetUsageIndex::Source> live;
        std::string current;
        if (editor.sceneSerializer_.SerializeToString(scene, current, s.error))
          live.push_back({editor.documents_.ActiveGuid(), "編集中のシーン",
                          current, true});
        for (const auto &[guid, doc] : editor.documents_.Documents())
          if (doc.loaded && guid != editor.documents_.ActiveGuid())
            live.push_back({guid, doc.path, doc.working, true});
        for (const auto &[guid, doc] : editor.scriptAssets_.Documents())
          if (doc.component)
            live.push_back(
                {guid, doc.path, doc.component->GetGraph().ToJson(), true});
        if (!s.guid.empty())
          live.push_back({s.guid, s.path.data(), Dump(s.document), true});
        s.usage.Refresh(*assets, live);
      }
      for (const auto &use : s.usage.Find(s.reviewGuid))
        ImGui::TextWrapped("%s — %zu 配置 %s%s%s", use.path.c_str(),
                           use.instances, use.indirect ? "間接 / " : "直接 / ",
                           use.via.c_str(),
                           use.unsaved ? " / 未保存を含む" : "");
      for (const auto &[path, error] : s.usage.Unknown())
        ImGui::TextWrapped("未確認: %s — %s", path.c_str(), error.c_str());
      if (s.reviewOpen) {
        ImGui::TextUnformatted("編集開始時 → 自分の変更");
        for (const auto &d : s.review.own)
          ImGui::TextWrapped("%s: %s → %s", d.path.c_str(), d.before.c_str(),
                             d.after.c_str());
        ImGui::TextUnformatted("編集開始時 → 外部の変更");
        for (const auto &d : s.review.incoming)
          ImGui::TextWrapped("%s: %s → %s", d.path.c_str(), d.before.c_str(),
                             d.after.c_str());
        if (s.review.conflict)
          ImGui::TextWrapped("競合があります。新規ファイルへ保存するか、外部の"
                             "内容を読み直してください。");
        ImGui::BeginDisabled(locked || s.review.conflict);
        if (ImGui::Button("共有元へ保存する")) {
          if (CoauthorAssetService::Save(*assets, s.review, s.error)) {
            if (s.review.guid == s.guid)
              s.baseline = s.review.local;
            s.reviewOpen = false;
            editor.assetBrowser_.Refresh();
          }
        }
        ImGui::EndDisabled();
        if (ImGui::Button("未保存の改造を別名にする")) {
          s.guid.clear();
          s.reviewOpen = false;
        }
        if (auto *root = scene.FindGameObject(editor.selectedGameObjectId_))
          if (ImGui::Button("この配置だけの改造にする"))
            if (auto *script = root->GetComponent<VisualScriptComponent>()) {
              std::string before;
              if (editor.CaptureSceneSnapshot(scene, before) &&
                  AssetCustomizationService::Begin(*script, s.error))
                editor.CommitHistory(scene, "共有処理を個別化",
                                     std::move(before), root->GetId());
            }
      }
    }
    if (ImGui::CollapsingHeader("ゲームスターターを作成・再利用",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::BeginDisabled(locked || s.test.IsOpen());
      if (!s.starterFolder[0])
        Buffer(
            s.starterFolder,
            AssetPaths::Text(AssetPaths::From(assets->GetAssetRootDirectory()) /
                             "MyGames/NewGame"));
      const char *kinds[] = {"2Dアクション", "3Dアクション"};
      ImGui::Combo("ゲームの種類", &s.starterKind, kinds, 2);
      ImGui::InputText("作成先フォルダー", s.starterFolder.data(),
                       s.starterFolder.size());
      if (ImGui::Button("標準スターターの作成内容を確認"))
        StarterPackageService::Builtin(
            *assets, s.starterKind, s.starterFolder.data(), s.starter, s.error);
      if (format == "CG2Starter" && !s.guid.empty() &&
          ImGui::Button("このスターターを複製する内容を確認"))
        StarterPackageService::Clone(*assets, s.guid, s.starterFolder.data(),
                                     s.starter, s.error);
      if (s.starter.files.valid && !s.starter.files.applied) {
        ImGui::TextUnformatted(
            "作成するファイル（既存ファイルは上書きしません）");
        ImGui::BeginChild("StarterFiles", {0, 120}, true);
        for (const auto &file : s.starter.files.files)
          ImGui::TextUnformatted(file.destination.c_str());
        for (const auto &shared : s.starter.shared)
          ImGui::TextWrapped("既存の共有素材を参照: %s", shared.c_str());
        ImGui::EndChild();
        if (ImGui::Button("スターターを作成")) {
          if (StarterPackageService::Apply(*assets, s.starter, s.error)) {
            editor.assetBrowser_.Refresh();
            Open(editor, s.starter.manifest);
          }
        }
      }
      GameProject::State project = s.starter.project;
      if (format == "CG2Starter") {
        try {
          GameProject p;
          if (p.LoadJson(Dump(s.document.object.at("project")), s.error))
            project = p.GetState();
        } catch (const std::exception &e) {
          s.error = e.what();
        }
      }
      if (!project.sceneOrder.empty()) {
        if (ImGui::Button("ゲーム構成の末尾へ登録して起動シーンを開く")) {
          for (const auto &id : project.sceneOrder)
            if (!editor.gameProject_.Contains(id))
              editor.gameProject_.Add(id, s.error);
          editor.RequestCompositionScene(project.startupSceneGuid);
        }
        ImGui::SameLine();
        if (ImGui::Button("★起動シーンに指定"))
          editor.gameProject_.SetStartup(project.startupSceneGuid, s.error);
      }
      if (ImGui::Button("現在の保存済み構成をチーム用スターターに保存")) {
        std::string guid;
        const auto path = AssetPaths::Text(
            AssetPaths::From(s.starterFolder.data()) / "Team.starter.json");
        bool dirty = editor.IsPrefabEditing();
        if (editor.HasComposition())
          editor.CaptureComposition(scene, s.error);
        for (const auto &[id, doc] : editor.documents_.Documents()) {
          (void)doc;
          dirty = dirty || editor.documents_.IsDirty(id);
        }
        for (const auto &[id, doc] : editor.scriptAssets_.Documents()) {
          (void)id;
          dirty = dirty || (doc.component && doc.component->IsGraphDirty());
        }
        if (dirty)
          s.error = "未保存の編集があります。ゲーム構成の「すべて保存」後に書き"
                    "出してください。";
        else if (StarterPackageService::Capture(*assets, editor.gameProject_,
                                                path, guid, s.error)) {
          Open(editor, guid);
          editor.assetBrowser_.Refresh();
        }
      }
      ImGui::EndDisabled();
    }
    if (!s.error.empty())
      ImGui::TextWrapped("%s", s.error.c_str());
  }
  ImGui::End();
  if ((locked || !s.show) && s.test.IsOpen())
    s.test.Stop();
  if (s.test.IsOpen()) {
    bool open = true;
    ImGui::SetNextWindowSize({650, 680}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("アセット独立テスト###AssetTest", &open)) {
      ImGui::TextUnformatted(
          "テスト用の複製だけを実行しています。変更は保存されません。");
      if (ImGui::Button(s.test.Paused() ? "再生" : "一時停止"))
        s.test.Pause(!s.test.Paused());
      ImGui::SameLine();
      bool step = ImGui::Button("1フレーム");
      ImGui::SameLine();
      if (ImGui::Button("開始状態へリセット"))
        s.test.Reset(s.error);
      ImGui::SameLine();
      if (ImGui::Button("テスト終了"))
        open = false;
      if (auto *target = s.test.Target()) {
        auto p = target->GetTransform().GetPosition();
        float v[3]{p.x, p.y, p.z};
        if (ImGui::DragFloat3("仮プレイヤーの位置", v, .1f))
          target->GetTransform().SetPosition({v[0], v[1], v[2]});
      }
      if (step || !s.test.Paused())
        s.test.Step(step ? 1.f / 60 : (std::min)(ImGui::GetIO().DeltaTime, .1f),
                    s.error);
      if (auto *subject = s.test.Subject()) {
        const auto p = subject->GetTransform().GetPosition();
        ImGui::Text("対象位置: %.2f, %.2f, %.2f", p.x, p.y, p.z);
        if (auto *motor = subject->GetComponent<CharacterMotorComponent>())
          ImGui::Text("接地: %s",
                      motor->GetState().grounded ? "はい" : "いいえ");
        if (auto *script = subject->GetComponent<VisualScriptComponent>()) {
          for (const auto &[name, v] : script->GetRuntimeVariables())
            if (v.type == VisualScriptValueType::Float) {
              float number = v.number;
              ImGui::PushID(name.c_str());
              if (ImGui::DragFloat(name.c_str(), &number, .1f))
                if (const auto *variable =
                        script->GetGraph().FindVariable(name))
                  script->SetSimulationVariable(
                      variable->id, VisualScriptParameterValue::Float(number),
                      s.error);
              ImGui::PopID();
            }
          for (const auto &[key, reason] : script->GetExplanations()) {
            (void)key;
            ImGui::Text("%s %s", reason.result ? "✓" : "×",
                        reason.label.c_str());
          }
          if (!script->GetLastError().empty())
            ImGui::TextWrapped("%s", script->GetLastError().c_str());
        }
        for (const auto &event : assets->GetAssets(AssetType::Event)) {
          ImGui::PushID(event.guid.c_str());
          if (ImGui::SmallButton(("テスト送信: " + event.filePath).c_str())) {
            Coauthor::EventDefinition d;
            if (s.test.World()->EventSchema(event.guid, d, s.error)) {
              Coauthor::Values values;
              for (const auto &f : d.fields) {
                auto v = f.initial;
                if (f.type == VisualScriptValueType::Float)
                  v.number = 10;
                if (f.type == VisualScriptValueType::GameObject)
                  v.objectId = s.test.Target() ? s.test.Target()->GetId() : 0;
                values[f.id] = v;
              }
              s.test.World()->QueueTypedEvent(
                  subject->GetId(),
                  s.test.Target() ? s.test.Target()->GetId() : 0, event.guid,
                  values, s.error);
              s.test.Step(0, s.error);
            }
          }
          ImGui::PopID();
        }
      }
      if (editor.graphics_) {
        if (s.feature.empty()) {
          s.featureGraphics = editor.graphics_;
          s.feature = "Post.AssetTest";
          auto feature = std::make_unique<TestFeature>();
          feature->id = s.feature;
          feature->session = &s.test;
          editor.graphics_->Renderer().RegisterFeature(std::move(feature),
                                                       &s.error);
        }
        auto image = editor.graphics_->RenderMaterialPreview(
            *s.test.World(), s.test.World()->GetGameSession()->shaderTime,
            s.yaw, s.pitch, s.distance, {.045f, .05f, .06f, 1}, 1, 2, false,
            s.feature, s.feature, s.error, 480);
        if (image)
          s.image = image;
        if (s.image) {
          auto *textures = editor.graphics_->GetTextureManager();
          auto slot = textures->ReserveFeatureSrv();
          editor.graphics_->Renderer()
              .Device()
              .dx->GetDevice()
              ->CopyDescriptorsSimple(1, textures->GetFeatureSrvCPU(slot),
                                      s.image->srvCPU,
                                      D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
          float size = (std::min)(480.f, ImGui::GetContentRegionAvail().x);
          ImGui::Image(static_cast<ImTextureID>(static_cast<uintptr_t>(
                           textures->GetFeatureSrvGPU(slot).ptr)),
                       {size, size});
          if (ImGui::IsItemHovered()) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
              s.yaw += ImGui::GetIO().MouseDelta.x * .01f;
              s.pitch = std::clamp(s.pitch + ImGui::GetIO().MouseDelta.y * .01f,
                                   -1.4f, 1.4f);
            }
            s.distance = std::clamp(
                s.distance * (1 - ImGui::GetIO().MouseWheel * .1f), 1.f, 40.f);
          }
        }
      }
      for (const auto &restriction : s.test.Restrictions())
        ImGui::TextWrapped("%s", restriction.c_str());
      if (!s.error.empty())
        ImGui::TextWrapped("%s", s.error.c_str());
    }
    ImGui::End();
    if (!open)
      s.test.Stop();
  }
  if (!s.test.IsOpen() && !s.feature.empty()) {
    if (editor.graphics_) {
      std::string ignored;
      editor.graphics_->Renderer().RemoveFeature(s.feature, ignored);
    }
    s.feature.clear();
    s.image.reset();
  }
}
#else
void CoauthorEditor::Open(Editor &, const std::string &) {}
void CoauthorEditor::Inspector(Editor &, Scene &, GameObject &) {}
void CoauthorEditor::Draw(Editor &, Scene &, bool) {}
#endif
