#ifdef USE_IMGUI
#include "AssetManager.h"
#include "BehaviorModel.h"
#include "BehaviorPreview.h"
#include "GameObject.h"
#include "Scene.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptEditor.h"
#include "VisualScriptParameters.h"
#include "externals/imgui/imgui.h"
#include <Windows.h>
#include <algorithm>
#include <array>
#include <commdlg.h>
#include <filesystem>
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
using K = BehaviorParameter::Kind;
using J = Behaviors::Json;
using namespace VisualScriptJson;
namespace {
bool Text(const char *label, std::string &value, size_t capacity = 2048) {
    std::vector<char> bytes(capacity, 0);
    std::copy_n(value.data(), (std::min)(value.size(), capacity - 1), bytes.data());
    if (!ImGui::InputText(label, bytes.data(), bytes.size()))
        return false;
    value = bytes.data();
    return true;
}
std::string File(bool saving, const wchar_t *filter) {
    std::array<wchar_t, 4096> path{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFile = path.data();
    dialog.nMaxFile = static_cast<DWORD>(path.size());
    dialog.lpstrFilter = filter;
    dialog.lpstrDefExt = saving ? L"vscript" : nullptr;
    dialog.Flags =
        OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (saving ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (!(saving ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog)))
        return {};
    const auto utf8 = std::filesystem::path(path.data()).generic_u8string();
    return {reinterpret_cast<const char *>(utf8.data()), utf8.size()};
}
float NewTop(const VisualScriptGraph &g) {
    float y = 80;
    for (const auto &n : g.GetNodes())
        y = (std::max)(y, n.y + VisualScriptGraph::GetNodeHeight(n) + 80);
    return y;
}
bool Field(const BehaviorParameter &p, J &value, AssetManager *assets, GameObject *owner,
           float width = -1) {
    bool changed = false;
    ImGui::SetNextItemWidth(width);
    if (p.kind == K::Float) {
        float x = static_cast<float>(value.number);
        changed = p.hasRange
                      ? ImGui::SliderFloat("###Value", &x, p.minimum, p.maximum,
                                           ("%.2f " + p.unit).c_str())
                      : ImGui::DragFloat("###Value", &x, p.step, 0, 0, ("%.2f " + p.unit).c_str());
        if (changed)
            value = Number(x);
    } else if (p.kind == K::Boolean) {
        bool x = value.boolean;
        changed = ImGui::Checkbox("有効###Value", &x);
        if (changed)
            value = Boolean(x);
    } else if (p.kind == K::Vector3 || p.kind == K::Color) {
        float x[3] = {static_cast<float>(value.array[0].number),
                      static_cast<float>(value.array[1].number),
                      static_cast<float>(value.array[2].number)};
        changed = p.kind == K::Color ? ImGui::ColorEdit3("###Value", x, ImGuiColorEditFlags_Float)
                                     : ImGui::DragFloat3("###Value", x, p.step);
        if (changed) {
            value = Array();
            for (float v : x)
                value.array.push_back(Number(v));
        }
    } else if (p.kind == K::GameObject) {
        auto *scene = owner ? owner->GetScene() : nullptr;
        auto *target = scene ? scene->FindGameObject(static_cast<uint64_t>(value.number)) : nullptr;
        const char *label = target               ? target->GetName().c_str()
                            : value.number       ? "参照先がありません"
                            : p.role == "camera" ? "配置先のゲームカメラ"
                            : p.role == "self"   ? "このオブジェクト"
                                                 : "未指定";
        if (ImGui::BeginCombo("###Value", label)) {
            if (ImGui::Selectable(p.role == "camera" ? "自動でゲームカメラを使用"
                                  : p.role == "self" ? "このオブジェクトを使用"
                                                     : "未指定",
                                  value.number == 0)) {
                value = Number(0);
                changed = true;
            }
            if (scene)
                for (const auto &o : scene->GetGameObjects())
                    if (ImGui::Selectable(
                            (o->GetName() + "###" + std::to_string(o->GetId())).c_str(),
                            target == o.get())) {
                        value = Number(static_cast<double>(o->GetId()));
                        changed = true;
                    }
            ImGui::EndCombo();
        }
    } else {
        std::string caption = value.string;
        if (assets)
            if (const auto *info = assets->FindAsset(value.string)) {
                const auto name =
                    std::filesystem::path(
                        std::u8string(reinterpret_cast<const char8_t *>(info->filePath.data()),
                                      info->filePath.size()))
                        .filename()
                        .u8string();
                caption.assign(reinterpret_cast<const char *>(name.data()), name.size());
            }
        if (p.role == "audio") {
            if (ImGui::Button((caption.empty() ? "音声を選ぶ" : caption).c_str())) {
                auto path = File(false, L"Audio\0*.wav;*.ogg;*.mp3\0\0");
                if (!path.empty() && (!assets || assets->IsAssetPathAllowed(path))) {
                    std::error_code ec;
                    const auto relative = std::filesystem::relative(
                        std::filesystem::path(std::u8string(
                            reinterpret_cast<const char8_t *>(path.data()), path.size())),
                        std::filesystem::current_path(), ec);
                    value = String(ec ? path : relative.generic_string());
                    changed = true;
                }
            }
        } else if (p.role == "animation") {
            changed = Text("再生クリップ###Value", value.string, 129);
        } else if (ImGui::BeginCombo("###Value",
                                     caption.empty() ? "素材を選ぶ" : caption.c_str())) {
            if (assets)
                for (auto type : {AssetType::ShaderGraph, AssetType::PostStack, AssetType::Material,
                                  AssetType::Texture, AssetType::VisualScript}) {
                    if (p.role == "effect" && type != AssetType::ShaderGraph &&
                        type != AssetType::PostStack)
                        continue;
                    if (p.role == "material" && type != AssetType::Material)
                        continue;
                    if (p.role == "texture" && type != AssetType::Texture)
                        continue;
                    for (const auto &info : assets->GetAssets(type))
                        if (ImGui::Selectable(info.filePath.c_str(), value.string == info.guid)) {
                            value = String(info.guid);
                            changed = true;
                        }
                }
            ImGui::EndCombo();
        }
        if (assets && ImGui::BeginDragDropTarget()) {
            if (const auto *payload = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID"))
                if (payload->DataSize > 0 && payload->DataSize < 256) {
                    const std::string guid(static_cast<const char *>(payload->Data));
                    if (const auto *info = assets->FindAsset(guid)) {
                        const bool allowed =
                            p.role == "effect"     ? (info->type == AssetType::ShaderGraph ||
                                                      info->type == AssetType::PostStack)
                            : p.role == "texture"  ? info->type == AssetType::Texture
                            : p.role == "material" ? info->type == AssetType::Material
                                                   : false;
                        if (allowed) {
                            value = String(guid);
                            changed = true;
                        }
                    }
                }
            ImGui::EndDragDropTarget();
        }
    }
    return changed;
}
bool Definition(const VisualScriptGraph &root, const VisualScriptNode &node, AssetManager *assets,
                BehaviorDefinition &d, std::string &error) {
    if (node.behaviorAsset.empty()) {
        if (auto *local = root.FindBehavior(node.behaviorId)) {
            d = *local;
            return true;
        }
        error = "処理の定義がありません。";
        return false;
    }
    struct Cache {
        BehaviorDefinition d;
        std::string error;
        double next = 0;
    };
    static std::map<std::string, Cache> cache;
    auto &c = cache[node.behaviorAsset + ":" + node.behaviorId];
    if (ImGui::GetTime() >= c.next) {
        c.next = ImGui::GetTime() + .5;
        c.error.clear();
        Behaviors::Resolve(root, node, assets, c.d, c.error);
    }
    d = c.d;
    error = c.error;
    return error.empty() && !d.id.empty();
}
} // namespace
void VisualScriptEditor::DrawBehaviorNode(VisualScriptComponent &component, VisualScriptNode &node,
                                          float width, const std::function<void(float)> &cursor) {
    auto &root = component.GetGraph();
    auto &graph = ActiveGraph(root);
    BehaviorDefinition definition;
    std::string error;
    if (!Definition(root, node, component.GetAssetManager(), definition, error)) {
        cursor(0);
        ImGui::TextWrapped("%s", error.c_str());
        return;
    }
    float y = 0;
    cursor(y);
    ImGui::TextWrapped("%s", definition.description.c_str());
    y += 56;
    cursor(y);
    if (ImGui::SmallButton("内部の処理を開く###OpenBehavior")) {
        if (node.behaviorAsset.empty())
            NavigateGraph(node.behaviorId);
        else if(!component.CustomizationJson().empty()){
            behaviorCopyNode_=node.id;behaviorCopyGraph_=graph.GetGraphId();
        }
        else if (root.FindGraph(node.behaviorAsset + ":" + node.behaviorId))
            NavigateGraph(node.behaviorAsset + ":" + node.behaviorId);
        else {
            behaviorOpenAsset_ = node.behaviorAsset;
            behaviorOpenGraph_ = node.behaviorId;
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(executionLocked_ || (component.GetOwner() && component.GetOwner()->GetScene() && component.GetOwner()->GetScene()->IsRuntimeUpdateEnabled()));
    if (ImGui::SmallButton("自分用にコピー###CopyBehavior")) {
        behaviorCopyNode_ = node.id;
        behaviorCopyGraph_ = graph.GetGraphId();
    }
    ImGui::EndDisabled();
    y += 28;
    cursor(y);
    if (ImGui::SmallButton("演出を確認###PreviewBehavior")) {
        behaviorPreviewNode_ = node.id;
        behaviorPreviewGraph_ = graph.GetGraphId();
    }
    y += 28;
    cursor(y);
    ImGui::TextDisabled("%s", node.behaviorAsset.empty()
                                  ? "このスクリプト内の処理"
                                  : "共有アセットの処理（内部の編集は使用先へ反映）");
    y += 28;
    ImGui::BeginDisabled(component.GetOwner() && component.GetOwner()->GetScene() &&
                         component.GetOwner()->GetScene()->IsRuntimeUpdateEnabled());
    if (definition.whileCondition) {
        cursor(y);
        ImGui::SetNextItemWidth(width);
        const auto before = graph;
        const char *modes[] = {"接続した条件／設定値", "スプリント中", "移動中", "接地中",
                               "常に有効"};
        if (ImGui::Combo("###BehaviorCondition", &node.behaviorCondition, modes, 5))
            PushUndo(before);
        y += 28;
        if (node.behaviorCondition == 0 && !graph.FindInputLink(node.id, 1)) {
            cursor(y);
            const auto old = graph;
            if (ImGui::Checkbox("条件を満たす###BehaviorEnabled", &node.boolValue))
                PushUndo(old);
            y += 28;
        }
    } else {
        cursor(y);
        ImGui::SetNextItemWidth(width);
        const auto before = graph;
        const char *policies[] = {"再開始する", "実行中は新しい要求を無視", "待ち時間を延長する"};
        if (ImGui::Combo("###BehaviorRepeat", &node.behaviorRepeat, policies, 3))
            PushUndo(before);
        y += 28;
    }
    for (const auto &p : definition.parameters) {
        if (!p.visibleWhen.empty()) {
            auto it = node.behaviorOverrides.find(p.visibleWhen);
            auto parent = std::find_if(definition.parameters.begin(), definition.parameters.end(),
                                       [&](const auto &v) { return v.id == p.visibleWhen; });
            const bool show =
                it != node.behaviorOverrides.end()
                    ? it->second.boolean
                    : parent != definition.parameters.end() && parent->defaultValue.boolean;
            if (show != p.visibleValue)
                continue;
        }
        ImGui::PushID(p.id.c_str());
        cursor(y);
        ImGui::TextUnformatted(p.name.c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", p.description.c_str());
        auto port = std::find_if(node.functionInputs.begin(), node.functionInputs.end(),
                                 [&](const auto &port) {
                                     return port.id == p.id && port.type == Behaviors::PinType(p);
                                 });
        const int pin = port == node.functionInputs.end()
                            ? -1
                            : 2 + static_cast<int>(port - node.functionInputs.begin());
        const auto *link = pin >= 0 ? graph.FindInputLink(node.id, pin) : nullptr;
        y += 22;
        cursor(y);
        if (link) {
            if (const auto *source = graph.FindNode(link->sourceNodeId))
                ImGui::TextWrapped("接続した値を使用: %s", source->name.c_str());
            if (const auto *v = component.FindPinSnapshot(
                    node.id, VisualScriptRuntime::PinDirection::Input, pin, graph.GetGraphId());
                v && v->hasValue) {
                ImGui::SameLine();
                if (v->value.type == T::Float)
                    ImGui::Text("現在 %.2f", v->value.number);
            }
            if (ImGui::SmallButton("接続元へ移動"))
                NavigateGraph(graph.GetGraphId(), link->sourceNodeId);
            y += 28;
        } else {
            J value = p.defaultValue;
            auto saved = node.behaviorOverrides.find(p.id);
            bool valid = true;
            if (saved != node.behaviorOverrides.end()) {
                if (Behaviors::ValidateValue(p, saved->second, error))
                    value = saved->second;
                else
                    valid = false;
            }
            const bool changed =
                Field(p, value, component.GetAssetManager(), component.GetOwner(), width);
            const bool activated = ImGui::IsItemActivated();
            if (activated || (changed && (p.kind == K::Boolean || p.kind == K::Asset ||
                                          p.kind == K::GameObject)))
                PushUndo(graph);
            if (changed)
                node.behaviorOverrides[p.id] = value;
            if (saved != node.behaviorOverrides.end()) {
                cursor(y + 28);
                if (ImGui::SmallButton("既定値へ戻す")) {
                    PushUndo(graph);
                    node.behaviorOverrides.erase(p.id);
                }
                ImGui::SameLine();
                ImGui::TextDisabled(valid ? "個別設定" : "未適用：型や範囲を確認");
                y += 28;
            }
            y += 32;
        }
        ImGui::PopID();
    }
    ImGui::EndDisabled();
    if (const auto found = component.GetBehaviorStatus().find(node.id);
        found != component.GetBehaviorStatus().end()) {
        cursor(y);
        ImGui::Text("%s  %.2f秒", found->second.state.c_str(), found->second.elapsed);
        y += 24;
        cursor(y);
        ImGui::TextWrapped("%s", found->second.reason.c_str());
        y += 48;
        for (const auto &warning : found->second.warnings) {
            cursor(y);
            ImGui::TextWrapped("%s", warning.c_str());
            y += 40;
        }
    }
    for (const auto &[id, value] : node.behaviorOverrides)
        if (std::none_of(definition.parameters.begin(), definition.parameters.end(),
                         [&](const auto &p) { return p.id == id; })) {
            cursor(y);
            ImGui::TextWrapped("未適用の設定を保持: %s", id.c_str());
            y += 40;
            (void)value;
        }
}
void VisualScriptEditor::DrawBehaviorBar(VisualScriptComponent &component) {
    auto &root = component.GetGraph();
    if (behaviorPreviewNode_) {
        const int id = std::exchange(behaviorPreviewNode_, 0);
        if (auto *graph = root.FindGraph(behaviorPreviewGraph_))
            if (auto *call = graph->FindNode(id)) {
                if (!behaviorPreview_)
                    behaviorPreview_ = std::make_shared<BehaviorPreview>();
                behaviorPreview_->Open(component, root, *call, status_);
            }
    }
    if (behaviorPreview_)
        behaviorPreview_->Draw();
    const bool locked =
        executionLocked_ || (component.GetOwner() && component.GetOwner()->GetScene() &&
                             component.GetOwner()->GetScene()->IsRuntimeUpdateEnabled());
    if (locked) behaviorCopyNode_ = 0;
    if (behaviorCopyNode_ && !locked) {
        const int node = std::exchange(behaviorCopyNode_, 0);
        const auto before = root;
        if (Behaviors::CopyLocal(root, node, component.GetAssetManager(), status_,
                                 behaviorCopyGraph_)) {
            PushUndo(before);
            NavigateGraph(root.FindGraph(behaviorCopyGraph_)->FindNode(node)->behaviorId);
        }
    }
    const auto addShared = [&](const BehaviorDefinition &definition, const std::string &guid) {
        const auto before = root;
        const float y = NewTop(root);
        const int call = root.AddBehaviorCall(definition, 440, y).id;
        root.FindNode(call)->behaviorAsset = guid;
        const int event =
            root.AddNode(definition.whileCondition ? N::EventUpdate : N::EventCustom, 80, y).id;
        if (!definition.whileCondition)
            root.FindNode(event)->stringValue = "RunBehavior";
        root.Connect(event, 0, call, 0);
        PushUndo(before);
        NavigateGraph("main", call);
        status_ = "目的別ノードを追加しました。シーンまたはスクリプトを保存してください。";
    };
    ImGui::BeginDisabled(locked);
    if (ImGui::Button("目的から追加###AddBehavior"))
        ImGui::OpenPopup("BehaviorPresets");
    if (ImGui::BeginPopup("BehaviorPresets")) {
        const char *presets[] = {"スプリント中に画面端をぼかす", "被弾時に点滅して戻す",
                                 "攻撃の演出セット"};
        for (int i = 0; i < 3; ++i)
            if (ImGui::MenuItem(presets[i])) {
                const auto before = root;
                int call = 0;
                if (Behaviors::AddPreset(root, i, call, status_)) {
                    PushUndo(before);
                    NavigateGraph("main", call);
                }
            }
        ImGui::Separator();
        if (ImGui::MenuItem("空の目的別処理を作る")) {
            const auto before = root;
            auto &d = root.AddBehavior("新しい目的別処理", true);
            d.defaultCondition = 4;
            const auto id = d.id;
            const int call = root.AddBehaviorCall(d, 440, NewTop(root)).id;
            const int event = root.AddNode(N::EventUpdate, 80, root.FindNode(call)->y).id;
            root.Connect(event, 0, call, 0);
            PushUndo(before);
            NavigateGraph(id);
        }
        if (ImGui::BeginMenu("既存の処理を呼び出す")) {
            for (const auto &d : root.GetBehaviors())
                if (ImGui::MenuItem(d.name.c_str())) {
                    addShared(d, {});
                    break;
                }
            ImGui::EndMenu();
        }
        if (component.GetAssetManager() && ImGui::BeginMenu("共有アセットから追加")) {
            for (const auto &info : component.GetAssetManager()->GetAssets(AssetType::VisualScript))
                if (ImGui::BeginMenu(info.filePath.c_str())) {
                    VisualScriptGraph library;
                    std::string error;
                    if (library.Load(info.filePath, error)) {
                        for (const auto &d : library.GetBehaviors())
                            if (ImGui::MenuItem(d.name.c_str()))
                                addShared(d, info.guid);
                    } else
                        ImGui::TextWrapped("%s", error.c_str());
                    ImGui::EndMenu();
                }
            ImGui::EndMenu();
        }
        ImGui::EndPopup();
    }
    if (!behaviorDropGuid_.empty()) {
        ImGui::OpenPopup("DroppedBehaviorAsset");
    }
    if (ImGui::BeginPopup("DroppedBehaviorAsset")) {
        if (component.GetAssetManager()) {
            VisualScriptGraph library;
            const auto path = component.GetAssetManager()->GetAssetPath(behaviorDropGuid_);
            if (library.Load(path, status_)) {
                if (library.GetBehaviors().empty())
                    ImGui::TextUnformatted("このスクリプトには目的別処理がありません。");
                for (const auto &d : library.GetBehaviors())
                    if (ImGui::Selectable(d.name.c_str())) {
                        addShared(d, behaviorDropGuid_);
                        behaviorDropGuid_.clear();
                        ImGui::CloseCurrentPopup();
                    }
            }
        }
        if (ImGui::Button("閉じる")) {
            behaviorDropGuid_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    } else
        behaviorDropGuid_.clear();
    if (auto *definition = root.FindBehavior(activeGraphId_)) {
        ImGui::SameLine();
        if (ImGui::Button("公開設定###BehaviorFields")) {
            behaviorDraft_ = *definition;
            behaviorDraftRevision_ = root.ToJson();
            behaviorDialog_ = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("共有アセットへ書き出す###ExportBehavior")) {
            const auto path = File(true, L"Visual Script\0*.vscript\0\0");
            if (!path.empty() && component.GetAssetManager()) {
                if (!component.GetAssetManager()->IsAssetPathAllowed(path))
                    status_ = "Resources内へ保存してください。";
                else if (std::filesystem::exists(std::filesystem::path(std::u8string(
                             reinterpret_cast<const char8_t *>(path.data()), path.size()))))
                    status_ = "既存ファイルは上書きしません。別の名前を指定してください。";
                else {
                    VisualScriptGraph library;
                    library.GetBehaviors() = root.GetBehaviors();
                    library.GetFunctions() = root.GetFunctions();
                    if (library.Save(path, status_)) {
                        auto guid = component.GetAssetManager()->ImportVisualScript(path, &status_);
                        if (!guid.empty())
                            status_ =
                                "共有アセットを作成しました。アセットブラウザーから配置できます。";
                    }
                }
            }
        }
        ImGui::TextWrapped("目的別処理: %s / %s", definition->name.c_str(),
                           definition->whileCondition ? "条件の間だけ実行" : "一度実行");
        ImGui::TextDisabled("開始・更新・終了・中断の入口を編集できます。公開設定は固定IDで呼び出し"
                            "元へ反映します。");
        int uses = 0;
        for (const auto &n : root.GetNodes())
            if (n.type == N::RunBehavior && n.behaviorAsset.empty() &&
                n.behaviorId == definition->id)
                ++uses;
        ImGui::Text("このスクリプト内の使用箇所: %d", uses);
    }
    ImGui::EndDisabled();
    if (behaviorDialog_) {
        ImGui::OpenPopup("BehaviorConfiguration");
        behaviorDialog_ = false;
    }
    ImGui::SetNextWindowSize({700, 650}, ImGuiCond_FirstUseEver);
    if (ImGui::BeginPopupModal("BehaviorConfiguration", nullptr, ImGuiWindowFlags_None)) {
        Text("処理の名前", behaviorDraft_.name, 129);
        Text("説明", behaviorDraft_.description);
        Text("カテゴリ", behaviorDraft_.category, 129);
        ImGui::Checkbox("条件の間だけ実行", &behaviorDraft_.whileCondition);
        ImGui::BeginChild("BehaviorParameters", {0, -100}, true);
        int remove = -1;
        for (int i = 0; i < static_cast<int>(behaviorDraft_.parameters.size()); ++i) {
            auto &p = behaviorDraft_.parameters[i];
            ImGui::PushID(p.id.c_str());
            if (ImGui::TreeNode("PublicField", "%s", p.name.c_str())) {
                Text("表示名", p.name, 129);
                Text("説明", p.description);
                Text("分類", p.category, 129);
                Text("単位", p.unit, 65);
                int kind = static_cast<int>(p.kind);
                const char *kinds[] = {"数値", "ON/OFF",       "XYZ",
                                       "色",   "オブジェクト", "素材・クリップ"};
                if (ImGui::Combo("型", &kind, kinds, 6)) {
                    p.kind = static_cast<K>(kind);
                    p.defaultValue = p.kind == K::Boolean                         ? Boolean(false)
                                     : p.kind == K::Asset                         ? String("")
                                     : p.kind == K::Color || p.kind == K::Vector3 ? Array()
                                                                                  : Number(0);
                    if (p.kind == K::Color || p.kind == K::Vector3)
                        p.defaultValue.array = {Number(0), Number(0), Number(0)};
                    p.bindings.clear();
                }
                ImGui::TextUnformatted("初期値");
                Field(p, p.defaultValue, component.GetAssetManager(), component.GetOwner());
                if (p.kind == K::Float) {
                    ImGui::Checkbox("範囲を指定", &p.hasRange);
                    ImGui::DragFloat("最小", &p.minimum, .01f);
                    ImGui::DragFloat("最大", &p.maximum, .01f);
                    ImGui::DragFloat("刻み", &p.step, .01f, .0001f, 10000);
                }
                if (p.kind == K::GameObject || p.kind == K::Asset)
                    Text("用途（self/camera/effect/audio等）", p.role, 65);
                if (ImGui::BeginCombo("表示する条件",
                                      p.visibleWhen.empty() ? "常に表示" : p.visibleWhen.c_str())) {
                    if (ImGui::Selectable("常に表示"))
                        p.visibleWhen.clear();
                    for (const auto &other : behaviorDraft_.parameters)
                        if (other.kind == K::Boolean && other.id != p.id)
                            if (ImGui::Selectable(other.name.c_str()))
                                p.visibleWhen = other.id;
                    ImGui::EndCombo();
                }
                if (!p.visibleWhen.empty())
                    ImGui::Checkbox("条件がONのときに表示", &p.visibleValue);
                for (size_t b = 0; b < p.bindings.size(); ++b) {
                    ImGui::PushID(static_cast<int>(b));
                    auto &binding = p.bindings[b];
                    if (ImGui::BeginCombo("設定先ノード", std::to_string(binding.node).c_str())) {
                        for (const auto &n : behaviorDraft_.graph.GetNodes())
                            if (ImGui::Selectable((n.name + " #" + std::to_string(n.id)).c_str())) {
                                binding.node = n.id;
                                binding.field.clear();
                            }
                        ImGui::EndCombo();
                    }
                    if (auto *n = behaviorDraft_.graph.FindNode(binding.node))
                        if (ImGui::BeginCombo("設定項目", binding.field.c_str())) {
                            for (const auto &field :
                                 VisualScriptAuthoring::GetParameters(n->type)) {
                                auto copy = *n;
                                std::string error;
                                if (VisualScriptAuthoring::SetParameter(copy, field.id,
                                                                        p.defaultValue, error) &&
                                    ImGui::Selectable(field.displayName.c_str()))
                                    binding.field = field.id;
                            }
                            ImGui::EndCombo();
                        }
                    if (ImGui::SmallButton("割り当てを解除")) {
                        p.bindings.erase(p.bindings.begin() + static_cast<ptrdiff_t>(b));
                        ImGui::PopID();
                        break;
                    }
                    ImGui::PopID();
                }
                if (ImGui::SmallButton("内部の設定項目へ割り当て"))
                    p.bindings.push_back({0, {}});
                if (ImGui::SmallButton("公開項目を削除"))
                    remove = i;
                ImGui::TextDisabled("固定ID: %s", p.id.c_str());
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (remove >= 0)
            behaviorDraft_.parameters.erase(behaviorDraft_.parameters.begin() + remove);
        ImGui::BeginDisabled(behaviorDraft_.parameters.size() >= 16);
        if (ImGui::Button("公開項目を追加")) {
            BehaviorParameter p;
            p.id = VisualScriptParameters::NewId();
            p.name = "設定" + std::to_string(behaviorDraft_.parameters.size() + 1);
            p.defaultValue = Number(0);
            behaviorDraft_.parameters.push_back(p);
        }
        ImGui::EndDisabled();
        ImGui::EndChild();
        ImGui::BeginDisabled(locked);
        if (ImGui::Button("適用")) {
            if (root.ToJson() != behaviorDraftRevision_)
                status_ = "編集中にグラフが変わりました。設定を開き直してください。";
            else {
                auto edited = root;
                if (auto *d = edited.FindBehavior(behaviorDraft_.id)) {
                    *d = behaviorDraft_;
                    Behaviors::Synchronize(*d);
                    edited.RefreshBehaviorSignatures();
                    const auto errors = VisualScriptAuthoring::Validate(edited);
                    if (errors.empty()) {
                        const auto before = root;
                        authoringChanges_ = VisualScriptAuthoring::Diff(root, edited);
                        PushUndo(before);
                        root = std::move(edited);
                        ImGui::CloseCurrentPopup();
                        status_ =
                            "公開設定を反映しました。接続や型の変更は変更一覧で確認できます。";
                    } else
                        status_ = errors.front();
                }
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

#endif // USE_IMGUI
