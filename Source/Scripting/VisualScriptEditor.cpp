#include "BehaviorModel.h"
#include "NodeExamples.h"
#include "EditorCommands.h"
#include "EditorTheme.h"
#include "CoauthorNodeUI.h"
#include "VisualScriptMaterialUI.h"
#include "VisualScriptMaterialNodes.h"
#include "VisualScriptPostNodes.h"
#include "ControllerSettings.h"
#include "PlayerControlsGraph.h"
#include "CharacterMotorComponent.h"
#include "VisualScriptEditor.h"

#include "GameObject.h"
#include "InputManager.h"
#include "ModelRendererComponent.h"
#include "Material.h"
#include "Scene.h"
#include "SceneNavigator.h"
#include "AssetManager.h"
#include "ShaderManager.h"
#include <filesystem>
#include "VisualScriptComponent.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cctype>
#include <cmath>
#include <unordered_map>
#include <functional>
#include <sstream>
#include <set>
#include "VisualScriptParameters.h"
#include <commdlg.h>
#include <string_view>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#pragma comment(lib,"comdlg32.lib")
#endif

namespace {

constexpr float kNodeWidth = 260.0f;
constexpr float kNodeHeight = 340.0f;
#ifdef USE_IMGUI
constexpr float kPinStartY = 55.0f;
constexpr float kPinSpacing = 27.0f;

ImU32 GetPinColor(VisualScriptValueType type) {
    switch (type) {
    case VisualScriptValueType::Execution: return IM_COL32(245, 245, 245, 255);
    case VisualScriptValueType::Boolean: return IM_COL32(220, 80, 80, 255);
    case VisualScriptValueType::Float: return IM_COL32(90, 210, 130, 255);
    case VisualScriptValueType::Vector3: return IM_COL32(245, 195, 65, 255);
    case VisualScriptValueType::GameObject: return IM_COL32(190, 100, 235, 255);
    }
    return IM_COL32_WHITE;
}

// Muted headers retain the dark editor background; accents identify categories.
// Selection, execution, error and breakpoint colors are drawn independently.
struct NodeCategoryStyle {
    const char* label;
    ImU32 header;
    ImU32 accent;
};

const std::array<NodeCategoryStyle, 12>& GetNodeCategoryStyles() {
    static constexpr std::array<NodeCategoryStyle, 12> styles = {{
        {"イベント",       IM_COL32(82,38,44,255), IM_COL32(220,115,128,255)},
        {"入力",           IM_COL32(31,53,85,255), IM_COL32(112,165,235,255)},
        {"制御・タイマー",   IM_COL32(83,55,29,255), IM_COL32(226,167,88,255)},
        {"論理・比較",       IM_COL32(72,65,29,255), IM_COL32(206,188,93,255)},
        {"値",             IM_COL32(43,52,67,255), IM_COL32(153,172,202,255)},
        {"計算",           IM_COL32(31,68,47,255), IM_COL32(113,194,142,255)},
        {"変数",           IM_COL32(61,41,83,255), IM_COL32(180,141,224,255)},
        {"GameObject",     IM_COL32(26,66,66,255), IM_COL32(100,190,188,255)},
        {"物理・判定",       IM_COL32(74,58,35,255), IM_COL32(214,180,113,255)},
        {"音声・演出",       IM_COL32(77,38,65,255), IM_COL32(215,133,183,255)},
        {"UI・ゲーム進行",   IM_COL32(43,44,82,255), IM_COL32(155,157,232,255)},
        {"デバッグ・その他", IM_COL32(50,52,58,255), IM_COL32(172,178,190,255)}
    }};
    return styles;
}

const NodeCategoryStyle& GetNodeCategoryStyle(VisualScriptNodeType type) {
    const auto& styles = GetNodeCategoryStyles();
    const auto* entry = VisualScriptGraph::FindNodeCatalogEntry(type);
    if (entry == nullptr) { return styles.back(); }
    // Entry events share one color even when listed under animation or game UI.
    if (std::string_view(VisualScriptGraph::GetNodeTypeName(type)).starts_with("Event")) { return styles[0]; }
    const std::string_view category(entry->category);
    if (category == "イベント") { return styles[0]; }
    if (category == "入力") { return styles[1]; }
    if (category == "制御" || category == "イベント / 制御" ||
        category.find("状態") != std::string_view::npos) {
        return styles[2];
    }
    if (category == "論理" || category == "比較") { return styles[3]; }
    if (category == "値") { return styles[4]; }
    if (category == "計算") { return styles[5]; }
    if (category == "変数") { return styles[6]; }
    if (category == "GameObject") { return styles[7]; }
    if (category.starts_with("物理")) { return styles[8]; }
    if (category == "演出" || category == "材質") {
        return styles[9];
    }
    if (category == "UI / ゲーム進行") { return styles[10]; }
    return styles.back();
}

ImVec2 GetInputPosition(
    const VisualScriptNode& node,
    int pinIndex,
    float originX,
    float originY,
    float zoom) {
    return {
        originX + node.x * zoom,
        originY + (node.y + kPinStartY + pinIndex * kPinSpacing) * zoom
    };
}

ImVec2 GetOutputPosition(
    const VisualScriptNode& node,
    int pinIndex,
    float originX,
    float originY,
    float zoom) {
    return {
        originX + (node.x + kNodeWidth) * zoom,
        originY + (node.y + kPinStartY + pinIndex * kPinSpacing) * zoom
    };
}
#endif

#ifdef USE_IMGUI
std::string FormatDebugValue(const VisualScriptRuntime::DebugValue& value, const VisualScriptComponent& component) {
    char text[160]{};
    switch (value.type) {
    case VisualScriptValueType::Boolean: return value.boolean ? "true" : "false";
    case VisualScriptValueType::Float: {
        if (!std::isfinite(value.number)) { return std::isnan(value.number) ? "NaN" : value.number > 0 ? "+Inf" : "-Inf"; }
        std::snprintf(text, sizeof(text), "%.6g", static_cast<double>(value.number));
        std::string result = text;
        if (result.find_first_of(".eE") == std::string::npos) { result += ".0"; }
        return result;
    }
    case VisualScriptValueType::Vector3:
        std::snprintf(text, sizeof(text), "(%.4g, %.4g, %.4g)",
            static_cast<double>(value.vector.x), static_cast<double>(value.vector.y), static_cast<double>(value.vector.z));
        return text;
    case VisualScriptValueType::GameObject: {
        if (value.objectId == 0) { return "なし"; }
        const GameObject* owner = component.GetOwner();
        const Scene* scene = owner != nullptr ? owner->GetScene() : nullptr;
        const GameObject* object = scene != nullptr ? scene->FindGameObject(value.objectId) : nullptr;
        if (object != nullptr && !object->IsPendingDestroy()) { return object->GetName(); }
        return "削除済み: " + (value.objectName.empty() ? "#" + std::to_string(value.objectId) : value.objectName);
    }
    default: return "実行ピン";
    }
}

const VisualScriptRuntime::PinSnapshot* CurrentPinSnapshot(const VisualScriptComponent& component,
    const VisualScriptNode& node, VisualScriptRuntime::PinDirection direction, int pin, const VisualScriptGraph& graph, uint64_t callId = 0) {
    const auto* snapshot = component.FindPinSnapshot(node.id, direction, pin,graph.GetGraphId(),callId);
    if (snapshot == nullptr || snapshot->nodeType != node.type) { return nullptr; }
    if (direction == VisualScriptRuntime::PinDirection::Input) {
        const auto* link = graph.FindInputLink(node.id, pin);
        if (link == nullptr) { if (!snapshot->usedDefault) { return nullptr; } }
        else if (snapshot->usedDefault || snapshot->linkId != link->id ||
            snapshot->sourceNodeId != link->sourceNodeId || snapshot->sourcePinIndex != link->sourcePinIndex) { return nullptr; }
    }
    return snapshot;
}

struct KeyChoice {
    int code;
    std::string name;
    int category;
};

std::string GetSystemKeyName(int key) {
    if (key < 0 || key > 255) { return "不明なキー"; }
    const UINT scan = MapVirtualKeyW(static_cast<UINT>(key), MAPVK_VK_TO_VSC_EX);
    if (scan == 0) { return "不明なキー"; }
    LONG packed = static_cast<LONG>((scan & 0xffu) << 16);
    if ((scan & 0xff00u) == 0xe000u) { packed |= 1 << 24; }
    wchar_t name[64]{};
    const int length = GetKeyNameTextW(packed, name, static_cast<int>(std::size(name)));
    if (length == 0) { return "不明なキー"; }
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, name, length, nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, name, length, utf8.data(), bytes, nullptr, nullptr);
    return utf8;
}

const std::vector<KeyChoice>& GetKeyChoices() {
    static const std::vector<KeyChoice> choices = [] {
        std::vector<KeyChoice> keys = {
            {0, "未割り当て", 0}, {VK_SPACE, "Space", 0}, {VK_RETURN, "Enter", 0},
            {VK_TAB, "Tab", 0}, {VK_ESCAPE, "Esc", 0}, {VK_BACK, "Backspace", 0},
            {VK_UP, "↑ Up", 0}, {VK_DOWN, "↓ Down", 0}, {VK_LEFT, "← Left", 0}, {VK_RIGHT, "→ Right", 0},
            {VK_INSERT, "Insert", 0}, {VK_DELETE, "Delete", 0}, {VK_HOME, "Home", 0}, {VK_END, "End", 0},
            {VK_PRIOR, "Page Up", 0}, {VK_NEXT, "Page Down", 0}, {VK_SNAPSHOT, "Print Screen", 0},
            {VK_PAUSE, "Pause", 0}, {VK_SCROLL, "Scroll Lock", 0},
            {VK_SHIFT, "Shift (左右)", 2}, {VK_CONTROL, "Ctrl (左右)", 2}, {VK_MENU, "Alt (左右)", 2},
            {VK_LSHIFT, "L Shift", 2}, {VK_RSHIFT, "R Shift", 2},
            {VK_LCONTROL, "L Ctrl", 2}, {VK_RCONTROL, "R Ctrl", 2},
            {VK_LMENU, "L Alt", 2}, {VK_RMENU, "R Alt", 2},
            {VK_LWIN, "L Win", 2}, {VK_RWIN, "R Win", 2}, {VK_APPS, "Menu", 2}, {VK_CAPITAL, "Caps Lock", 2}
        };
        for (int key = 'A'; key <= 'Z'; ++key) { keys.push_back({key, std::string(1, static_cast<char>(key)), 1}); }
        for (int key = '0'; key <= '9'; ++key) { keys.push_back({key, std::string(1, static_cast<char>(key)), 1}); }
        for (int i = 0; i < 24; ++i) { keys.push_back({VK_F1 + i, "F" + std::to_string(i + 1), 3}); }
        for (int i = 0; i < 10; ++i) { keys.push_back({VK_NUMPAD0 + i, "Num " + std::to_string(i), 4}); }
        for (const KeyChoice key : {
            KeyChoice{VK_NUMLOCK, "Num Lock", 4}, {VK_ADD, "Num +", 4}, {VK_SUBTRACT, "Num -", 4},
            {VK_MULTIPLY, "Num *", 4}, {VK_DIVIDE, "Num /", 4}, {VK_DECIMAL, "Num .", 4}}) { keys.push_back(key); }
        // OEM key labels follow the active Windows keyboard layout (e.g. JIS).
        for (int key : {VK_OEM_1, VK_OEM_PLUS, VK_OEM_COMMA, VK_OEM_MINUS, VK_OEM_PERIOD,
            VK_OEM_2, VK_OEM_3, VK_OEM_4, VK_OEM_5, VK_OEM_6, VK_OEM_7, VK_OEM_102,
            VK_KANA, VK_CONVERT, VK_NONCONVERT}) { keys.push_back({key, GetSystemKeyName(key), 4}); }
        return keys;
    }();
    return choices;
}

std::string GetKeyName(int key) {
    for (const KeyChoice& choice : GetKeyChoices()) { if (choice.code == key) { return choice.name; } }
    return GetSystemKeyName(key);
}
#endif

} // namespace

void VisualScriptEditor::Draw(GameObject* selectedGameObject){
    DrawInternal(selectedGameObject,nullptr,{},0);
    // Edits made this frame went through references handed out earlier: mark them, so a cached
    // JSON read in between cannot stay behind.
    if(drewThisFrame_&&selectedGameObject)for(const auto& c:selectedGameObject->GetComponents())if(const auto* s=dynamic_cast<const VisualScriptComponent*>(c.get()))s->MarkGraphChanged();
}
void VisualScriptEditor::DrawDocument(VisualScriptComponent& component,const std::string& name,uint64_t identity){DrawInternal(nullptr,&component,name,identity);if(drewThisFrame_)component.MarkGraphChanged();}
void VisualScriptEditor::DrawInternal(GameObject* selectedGameObject,VisualScriptComponent* file,const std::string& name,uint64_t identity) {
#ifdef USE_IMGUI
    drewThisFrame_ = false;
    hoveredValueNodeId_ = 0;
    connectionHint_.clear();
    if (!ImGui::Begin("ビジュアルスクリプト###Visual Script")) {
        ImGui::End();
        return;
    }
    drewThisFrame_ = true;
    const uint64_t ownerId=selectedGameObject?selectedGameObject->GetId():identity;
    VisualScriptComponent* component = file?file:selectedGameObject != nullptr
        ? selectedGameObject->GetComponent<VisualScriptComponent>()
        : nullptr;
    const bool hasNative = selectedGameObject != nullptr && NativeScriptView::HasScripts(*selectedGameObject);
    if (hasNative && component != nullptr) {
        if (ImGui::RadioButton("Visual Script###ShowVisualGraph", !showNative_)) { showNative_ = false; }
        ImGui::SameLine(); if (ImGui::RadioButton("C++フロー###ShowNativeGraph", showNative_)) { showNative_ = true; }
    }
    if (hasNative && (component == nullptr || showNative_)) {
        nodeSearchRequested_ = false;
        if (ImGui::BeginPopup("AddVisualScriptNodePopup")) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); }
        nativeView_.Draw(*selectedGameObject);
        ImGui::End(); return;
    }
    if (component == nullptr) {
        nodeSearchRequested_ = false;
        if (ImGui::BeginPopup("AddVisualScriptNodePopup")) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); }
        ImGui::TextWrapped(
            "Visual ScriptまたはC++スクリプトを持つGameObjectを選択してください。");
        ImGui::End();
        return;
    }
    bool resetCanvas = false;
    if (currentGameObjectId_ != ownerId) {
        canvasZoom_ = EditorTheme::DpiScale();
        canvasScrollX_ = canvasScrollY_ = 0.0f;
        resetCanvas = true;
        currentGameObjectId_ = ownerId;
        publishNode_=0;customizationCompare_=customizationSave_=false;
        behaviorCopyNode_ = behaviorPreviewNode_ = 0;
        behaviorDropGuid_.clear();
        behaviorDialog_ = false;
        behaviorDraftRevision_.clear();
        debugStopSerial_ = 0;
        pendingFocusNodeId_ = 0;
        keyPickerNodeId_ = 0;
        openKeyPickerRequested_ = false;
        document_ = &component->GetGraph();
        activeGraphId_ = "main";
        pendingGraphId_.clear();
        graphViews_.clear();
        graphHistory_.clear();
        undoRequested_ = redoRequested_ = extractRequested_ = functionDialogRequested_ = false;
        ClearSelection();
        repairSource_ = repairTarget_ = 0;
        expandedPins_.clear();
        commentContextId_ = commentEditId_ = commentResizeId_ = 0;
        commentContextRequested_ = commentEditRequested_ = false;
        nodeDragComments_.clear();
        groupSelectionRequested_ = deleteSelectionRequested_ = duplicateSelectionRequested_ = arrangeSelectionRequested_ = false;
        nodeBodyDragCapture_ = false;
        marqueeSelecting_ = canvasPanning_ = false;
        nodeDragAnchorId_ = 0;
        nodeDragSelection_.clear();
        nodeDragChanged_ = false;
        draggingSourceNodeId_ = 0;
        nodeSearchRequested_ = false;
        undoStack_.clear();
        redoStack_.clear();
        authoringPreview_ = {}; authoringChanges_.clear(); authoringHighlights_.clear();
        authoringText_.assign(4096,0); authoringFileState_ = {}; authoringNextPoll_ = 0;
        status_.clear();
    }

    document_=&component->GetGraph();
    const Scene* scene = selectedGameObject?selectedGameObject->GetScene():nullptr;
    executionLocked_ = scene != nullptr && scene->HasPendingDebugFrame();
    const auto session = scene != nullptr ? scene->GetGameSession() : nullptr;
    if(session && session->GetDebugStopSerial()!=debugStopSerial_) {
        debugStopSerial_=session->GetDebugStopSerial();
        if(session->GetStoppedOwnerId()==ownerId&&session->GetStoppedNodeId()!=0)
            NavigateGraph(session->GetStoppedGraphId(),session->GetStoppedNodeId());
    }
    ApplyGraphNavigation();
    if(!behaviorFocusGraph_.empty()){NavigateGraph(behaviorFocusGraph_);behaviorFocusGraph_.clear();ApplyGraphNavigation();}
    if(runtimeFocusNode_!=0){const auto* body=component->GetGraph().FindGraph(runtimeFocusGraph_);if(body&&body->FindNode(runtimeFocusNode_))NavigateGraph(runtimeFocusGraph_,runtimeFocusNode_);runtimeFocusNode_=0;ApplyGraphNavigation();}
    if(!guideFocusNode_.empty()){auto* body=component->GetGraph().FindGraph(guideFocusGraph_);if(body)for(const auto& node:body->GetNodes())if(node.authoringId==guideFocusNode_)RequestNodeFocus(*body,node.id);guideFocusNode_.clear();}
    DrawExplanations(*component);
    DrawCustomizationBar(*component);
    DrawBehaviorBar(*component);
    DrawLearningBar(*component);
    DrawFunctionBar(*component);
    ApplyGraphNavigation();
    resetCanvas=resetCanvas||graphNavigationChanged_;graphNavigationChanged_=false;
    executionLocked_=executionLocked_||(scene&&scene->IsRuntimeUpdateEnabled()&&document_->FindBehavior(activeGraphId_));
    VisualScriptGraph& graph=ActiveGraph(*document_);
    PruneSelection(graph);
    if (executionLocked_) {
        commentResizeId_ = 0; commentContextRequested_ = commentEditRequested_ = false;
        nodeDragComments_.clear();
        nodeDragAnchorId_ = 0; nodeDragChanged_ = false; nodeDragSelection_.clear(); nodeBodyDragCapture_ = false;
        draggingSourceNodeId_ = 0;
        groupSelectionRequested_ = deleteSelectionRequested_ = duplicateSelectionRequested_ = arrangeSelectionRequested_ = false;
        keyPickerNodeId_ = 0; openKeyPickerRequested_ = false;
        ImGui::TextDisabled(scene&&scene->HasPendingDebugFrame()?"ノード実行前で停止中。F9でブレークポイントを切り替えできます。":"実行中の内部処理は読み取り専用です。変更は再生停止後に行ってください。");
    }
    const bool tabSearchRequested = !executionLocked_ && !marqueeSelecting_ && !canvasPanning_ &&
        nodeDragAnchorId_ == 0 && commentResizeId_ == 0 && draggingSourceNodeId_ == 0 && !ImGui::GetIO().WantTextInput &&
        !ImGui::IsAnyItemActive() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) && ImGui::IsKeyPressed(ImGuiKey_Tab, false);
    ImGui::BeginDisabled(executionLocked_);
    ImGui::Text("対象: %s", (selectedGameObject?selectedGameObject->GetName():name).c_str());
    ImGui::SameLine();
    if (ImGui::Button("保存###SaveVisualScript")) {
        status_ = component->SaveGraph()
            ? (component->GetScriptPath().empty()?"埋め込みグラフです。シーン／Prefabの保存でファイルへ反映します。":"Visual Scriptを保存しました。")
            : component->GetLastError();
    }
    ImGui::SameLine();
    if (ImGui::Button("再読み込み###ReloadVisualScript")) {
        const auto before = *document_;
        status_ = component->LoadGraph() ? "Visual Scriptを再読み込みしました。" : component->GetLastError();
        if (component->GetLastError().empty()) {
            if (before.ToJson() != document_->ToJson()) { PushUndo(before); }
            if(activeGraphId_!="main"){ImGui::EndDisabled();ImGui::End();return;}
            PruneSelection(graph); authoringPreview_ = {}; authoringNextPoll_ = 0;
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(activeGraphId_!="main");
    if (ImGui::Button("移動サンプルに戻す###ResetVisualScript")) {
        PushUndo(*document_);
        component->ResetToMovementSample();
        if(activeGraphId_!="main"){NavigateGraph("main");ImGui::EndDisabled();ImGui::End();return;}
        ClearSelection();
        status_ = "Wキー移動サンプルを作成しました。保存すると確定します。";
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("ノードを追加###AddVisualScriptNode")) {
        const ImVec2 mouse = ImGui::GetMousePos();
        RequestNodeSearch(graph, (canvasScrollX_ + 80.0f) / canvasZoom_,
            (canvasScrollY_ + 80.0f) / canvasZoom_, mouse.x, mouse.y);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(SelectionEmpty());
    if (ImGui::Button("選択を削除###DeleteVisualScriptNode")) {
        deleteSelectionRequested_ = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(undoStack_.empty());
    if (ImGui::Button("元に戻す###UndoVisualScript")) {
        undoRequested_=true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(redoStack_.empty());
    if (ImGui::Button("やり直す###RedoVisualScript")) {
        redoRequested_=true;
    }
    ImGui::EndDisabled();

    ImGui::BeginDisabled(SelectionEmpty());
    if (ImGui::Button("コピー###CopyVisualScriptNodes")) { CopySelectedNodes(graph); }
    ImGui::SameLine();
    if (ImGui::Button("複製###DuplicateVisualScriptNodes")) { DuplicateSelectedNodes(graph); }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(clipboardNodes_.empty() && clipboardComments_.empty());
    if (ImGui::Button("貼り付け###PasteVisualScriptNodes")) { PasteNodes(graph); }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(graph.GetNodes().empty());
    if (ImGui::Button("整頓###ArrangeVisualScriptNodes")) { ArrangeNodes(graph); }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("選択ノードを接続順に整頓します。未選択なら全体が対象です。 (Ctrl+L)");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(selectedNodeIds_.empty());
    if (ImGui::Button("グループ化###GroupVisualScriptNodes")) { CreateCommentFrame(graph, true, 40, 40); }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("選択: %d", static_cast<int>(selectedNodeIds_.size()));
    ImGui::SameLine();
    ImGui::TextDisabled("操作ガイド (?)");
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "空白を左ドラッグ: 範囲選択 / Shift+ドラッグ: 追加選択\n"
            "Shift+クリック: 追加 / Ctrl+クリック: 選択切り替え\n"
            "選択ノードの見出し・空白部分をドラッグ: グリッドに沿って移動 / Alt: 微調整\n"
            "Ctrl+G: グループ化 / Ctrl+L: 選択を整頓 (未選択なら全体)\n"
            "中ボタンドラッグ: 画面移動 / Ctrl+ホイール: ズーム\n"
            "空白を右クリック / Tab: ノード検索 / ピンから空白へドロップ: 接続候補\n"
            "Ctrl+A: 全選択 / Ctrl+C, X, V: コピー・切り取り・貼り付け\n"
            "Ctrl+D: 複製 / Delete: 削除 / Esc: 選択解除・ドラッグ取消\n"
            "Ctrl+Z: 元に戻す / Ctrl+Y または Ctrl+Shift+Z: やり直す / Ctrl+S: 保存");
    }

    ImGui::TextDisabled(
        "白=実行、赤=bool、緑=float、黄=Vector3、紫=GameObject。"
        "ピン間をドラッグして接続。空白へドロップすると接続候補を検索できます。");
    component->MigrateLegacyParameters();
    const auto parameterNamesBefore=graph.GetVariables();const auto parametersBefore=component->GetParameterState();
    ImGui::BeginDisabled(scene!=nullptr&&scene->IsRuntimeUpdateEnabled());
    DrawVariables(graph);
    ImGui::EndDisabled();
    bool parameterNamesChanged=parameterNamesBefore.size()!=graph.GetVariables().size();
    if(!parameterNamesChanged)for(size_t i=0;i<parameterNamesBefore.size();++i)if(parameterNamesBefore[i].name!=graph.GetVariables()[i].name||parameterNamesBefore[i].type!=graph.GetVariables()[i].type){parameterNamesChanged=true;break;}
    if(activeGraphId_!="main")for(auto& v:graph.GetVariables())v.metadata.exposed=false;
    if(parameterNamesChanged&&activeGraphId_=="main"){std::string parameterError;component->RestoreParameterState(parametersBefore,parameterError);}

    ImGui::EndDisabled();
    ImGui::TextDisabled("ブレークポイント: F9 / 見出しの右クリック (赤い丸)。停止ノード: 水色の枠。");
    DrawAuthoringPanel(*component);
    if(document_->FindGraph(activeGraphId_)!=&graph){ImGui::End();return;}
    if (!status_.empty()) {
        ImGui::TextWrapped("%s", status_.c_str());
    }
    if (activeGraphId_ == "main") {
        const auto* activeState =
            VisualScriptRuntime::ResolveState(graph, component->GetCurrentStateId());
        ImGui::TextUnformatted("状態管理");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(180);
        if (ImGui::BeginCombo("###StateNavigation",
                              activeState ? activeState->name.c_str() : "状態へ移動")) {
            for (const auto& state : graph.GetNodes())
                if (state.type == VisualScriptNodeType::EventState) {
                    const auto label =
                        state.name + (state.key == 1 ? " (初期)" : "") + "##" + state.stringValue;
                    if (ImGui::Selectable(label.c_str(),
                                          activeState && activeState->id == state.id))
                        RequestNodeFocus(graph, state.id);
                }
            ImGui::EndCombo();
        }
        if (activeState) {
            ImGui::SameLine();
            ImGui::Text("経過: %.2f秒", component->GetStateTime());
        }
        const bool hasStates =
            std::any_of(graph.GetNodes().begin(), graph.GetNodes().end(),
                        [](const auto& n) { return n.type == VisualScriptNodeType::EventState; });
        if (!hasStates && selectedGameObject &&
            selectedGameObject->GetComponent<CharacterMotorComponent>()) {
            ImGui::SameLine();
            ImGui::BeginDisabled(executionLocked_ || (scene && scene->IsRuntimeUpdateEnabled()));
            if (ImGui::Button("状態プリセットを追加###AddStatePreset")) {
                auto edited = graph;
                std::string error;
                if (PlayerControlsGraph::AddStateMachine(
                        edited,
                        selectedGameObject->GetComponent<CharacterMotorComponent>()->settings,
                        error)) {
                    PushUndo(graph);
                    graph = std::move(edited);
                    status_ =
                        "待機・移動・空中・ダッシュ・死亡を追加しました。HPが0以下になると操作を止めます。";
                    for (const auto& n : graph.GetNodes())
                        if (n.type == VisualScriptNodeType::EventState) {
                            RequestNodeFocus(graph, n.id);
                            break;
                        }
                } else
                    status_ = error;
            }
            ImGui::EndDisabled();
        }
    }
    DrawRuntimeErrors(*component);
    ImGui::TextDisabled("前回の実行ノード数: %d", component->GetLastExecutionCount());

    DrawExecutionTrace(*component);
    DrawRuntimeValues(*component);
    RefreshTraceHighlights(*component);
    ImGui::TextDisabled("ズーム: %.0f%%  (Ctrl + ホイール)", canvasZoom_ / EditorTheme::DpiScale() * 100.0f);
    ImGui::SameLine();
    if (ImGui::SmallButton("表示をリセット###ResetVisualScriptView")) {
        canvasZoom_ = EditorTheme::DpiScale();
        canvasScrollX_ = canvasScrollY_ = 0.0f;
        resetCanvas = true;
    }

    ImGui::SameLine();
    ImGui::TextDisabled("ノードの色 (?)");
    if (ImGui::IsItemHovered()) {
        ImGui::BeginTooltip();
        ImGui::TextUnformatted("見出しの色はノードの用途を表します。");
        for (const auto& style : GetNodeCategoryStyles()) {
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(style.accent),"■ %s",style.label);
        }
        ImGui::Separator();
        ImGui::TextUnformatted("ピンの色は値の型、枠の色は選択・実行・エラー状態を表します。");
        ImGui::EndTooltip();
    }

    ImGui::Checkbox("グリッドにスナップ###SnapVisualScriptGrid", &gridSnapEnabled_);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(
            "移動・追加・複製・整頓をグリッドに揃えます。Altを押しながらドラッグすると微調整できます。");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(72);
    const float steps[] = {16, 32, 64};
    int step = gridSpacing_ == 16 ? 0 : gridSpacing_ == 64 ? 2 : 1;
    if (ImGui::Combo("間隔###VisualScriptGridStep", &step,
                     "16\0"
                     "32\0"
                     "64\0"))
        gridSpacing_ = steps[step];
    ImGui::SameLine();
    ImGui::BeginDisabled(executionLocked_ ||
                         (graph.GetNodes().empty() && graph.GetCommentFrames().empty()));
    if (ImGui::Button("グリッドに揃える###AlignVisualScriptGrid"))
        AlignSelectionToGrid(graph);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(
            "選択したノード・枠を揃えます。未選択なら全体が対象です。1回のUndoで戻せます。");

    const ImVec2 canvasTopLeft = ImGui::GetCursorScreenPos();
    const ImVec2 canvasAvailable = ImGui::GetContentRegionAvail();
    const ImGuiIO& io = ImGui::GetIO();
    const bool canvasRegionHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
        ImGui::IsMouseHoveringRect(canvasTopLeft,
            ImVec2(canvasTopLeft.x + canvasAvailable.x, canvasTopLeft.y + canvasAvailable.y));
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) { canvasPanning_ = false; }
    if (canvasRegionHovered && !ImGui::IsAnyItemActive() && nodeDragAnchorId_ == 0 && commentResizeId_ == 0 && !marqueeSelecting_ &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) { canvasPanning_ = true; }
    if (canvasPanning_ && !ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
        canvasScrollX_ = (std::max)(0.0f, canvasScrollX_ - io.MouseDelta.x);
        canvasScrollY_ = (std::max)(0.0f, canvasScrollY_ - io.MouseDelta.y);
    }
    const bool zoomRequested = nodeDragAnchorId_ == 0 && commentResizeId_ == 0 && !marqueeSelecting_ && !canvasPanning_ && io.KeyCtrl && io.MouseWheel != 0.0f &&
        !ImGui::IsAnyItemActive() &&
        ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
        ImGui::IsMouseHoveringRect(canvasTopLeft,
            ImVec2(canvasTopLeft.x + canvasAvailable.x, canvasTopLeft.y + canvasAvailable.y));
    if (zoomRequested) {
        const float previousZoom = canvasZoom_;
        canvasZoom_ = std::clamp(previousZoom * std::pow(1.1f, io.MouseWheel), 0.25f, 2.0f * EditorTheme::DpiScale());
        const float ratio = canvasZoom_ / previousZoom;
        const ImVec2 mouse = ImGui::GetMousePos();
        const float anchorX = mouse.x - canvasTopLeft.x - canvasInsetX_;
        const float anchorY = mouse.y - canvasTopLeft.y - canvasInsetY_;
        // Keep the graph point under the cursor fixed, subject to scroll bounds.
        canvasScrollX_ = (std::max)(0.0f, (canvasScrollX_ + anchorX) * ratio - anchorX);
        canvasScrollY_ = (std::max)(0.0f, (canvasScrollY_ + anchorY) * ratio - anchorY);
    }
    bool focusRequested = false;
    if (pendingFocusNodeId_ != 0) {
        const auto* target = graph.FindNode(pendingFocusNodeId_);
        if (target == nullptr || target->type != pendingFocusNodeType_) {
            pendingFocusNodeId_ = 0;
        } else if (canvasAvailable.x > 1.0f && canvasAvailable.y > 1.0f) {
            const ImGuiStyle& style = ImGui::GetStyle();
            // Reserve room for padding and both scrollbars. Focus must still
            // work when the current zoom makes a node larger than the canvas.
            const float viewWidth = (std::max)(1.0f, canvasAvailable.x -
                2.0f * (style.WindowPadding.x + style.ChildBorderSize) - style.ScrollbarSize);
            const float viewHeight = (std::max)(1.0f, canvasAvailable.y -
                2.0f * (style.WindowPadding.y + style.ChildBorderSize) - style.ScrollbarSize);
            const float fit = (std::min)(viewWidth / (kNodeWidth + 64.0f), viewHeight / (VisualScriptGraph::GetNodeHeight(*target) + 64.0f));
            canvasZoom_ = std::clamp((std::min)(canvasZoom_, fit), 0.25f, 2.0f * EditorTheme::DpiScale());
            canvasScrollX_ = (std::max)(0.0f, (target->x + kNodeWidth * 0.5f) * canvasZoom_ - viewWidth * 0.5f);
            const float focusHeight = viewHeight >= VisualScriptGraph::GetNodeHeight(*target) * canvasZoom_ ? VisualScriptGraph::GetNodeHeight(*target) : 30.0f;
            canvasScrollY_ = (std::max)(0.0f, (target->y + focusHeight * 0.5f) * canvasZoom_ - viewHeight * 0.5f);
            pendingFocusNodeId_ = 0;
            focusRequested = true;
        }
    }
    float logicalWidth = 1800.0f;
    float logicalHeight = 1100.0f;
    for (const VisualScriptNode& node : graph.GetNodes()) {
        logicalWidth = (std::max)(logicalWidth, node.x + kNodeWidth + 64.0f);
        logicalHeight = (std::max)(logicalHeight, node.y + VisualScriptGraph::GetNodeHeight(node) + 64.0f);
    }
    for (const auto& frame : graph.GetCommentFrames()) {
        logicalWidth = (std::max)(logicalWidth, frame.x + frame.width + 64);
        logicalHeight = (std::max)(logicalHeight, frame.y + frame.height + 64);
    }
    const float canvasWidth = logicalWidth * canvasZoom_;
    const float canvasHeight = logicalHeight * canvasZoom_;
    ImGui::SetNextWindowContentSize(ImVec2(canvasWidth, canvasHeight));
    if (focusRequested || zoomRequested || resetCanvas || canvasPanning_) {
        ImGui::SetNextWindowScroll(ImVec2(canvasScrollX_, canvasScrollY_));
    }
    ImGui::BeginChild(
        "VisualScriptCanvas", ImVec2(0.0f, 0.0f), true,
        ImGuiWindowFlags_HorizontalScrollbar);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    canvasScrollX_ = ImGui::GetScrollX();
    canvasScrollY_ = ImGui::GetScrollY();
    canvasInsetX_ = origin.x + canvasScrollX_ - ImGui::GetWindowPos().x;
    canvasInsetY_ = origin.y + canvasScrollY_ - ImGui::GetWindowPos().y;
    const ImGuiStyle unscaledStyle = ImGui::GetStyle();
    // canvasZoom_ already includes the monitor scale, and so do the style and font,
    // so take it back out: text stays in proportion to node geometry at every DPI.
    const float canvasScale = canvasZoom_ / EditorTheme::DpiScale();
    ImGui::GetStyle().ScaleAllSizes(canvasScale);
    ImGui::SetWindowFontScale(canvasScale);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(
        origin, ImVec2(origin.x + canvasWidth, origin.y + canvasHeight),
        ImGui::GetColorU32(ImGuiCol_WindowBg));
    // Only submit visible grid lines; distant nodes must not make drawing the grid expensive.
    const auto clipMin = drawList->GetClipRectMin(), clipMax = drawList->GetClipRectMax();
    float visibleStep = gridSpacing_ * canvasZoom_;
    while (visibleStep < 8)
        visibleStep *= 2;
    const auto drawGrid = [&](float spacing, ImU32 color) {
        const float firstX = origin.x + std::ceil((clipMin.x - origin.x) / spacing) * spacing;
        const float firstY = origin.y + std::ceil((clipMin.y - origin.y) / spacing) * spacing;
        for (float x = firstX; x <= clipMax.x; x += spacing)
            drawList->AddLine({x, clipMin.y}, {x, clipMax.y}, color);
        for (float y = firstY; y <= clipMax.y; y += spacing)
            drawList->AddLine({clipMin.x, y}, {clipMax.x, y}, color);
    };
    drawGrid(visibleStep, ImGui::GetColorU32(ImGuiCol_TableBorderLight));
    drawGrid((std::max)(visibleStep, gridSpacing_ * 4 * canvasZoom_),
             ImGui::GetColorU32(ImGuiCol_TableBorderStrong));

    const ImVec2 mouse = ImGui::GetMousePos();
    const ImVec2 graphMouse((mouse.x - origin.x) / canvasZoom_, (mouse.y - origin.y) / canvasZoom_);
    const bool canvasHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
        ImGui::IsMouseHoveringRect(canvasTopLeft,
            ImVec2(canvasTopLeft.x + canvasAvailable.x, canvasTopLeft.y + canvasAvailable.y));
    if (!executionLocked_) { UpdateNodeDrag(graph); }
    const bool mouseOverCommentChrome = DrawCommentFrames(graph, origin.x, origin.y, canvasHovered);
    bool mouseOverNode = false;
    for (const VisualScriptNode& node : graph.GetNodes()) {
        if (graphMouse.x >= node.x && graphMouse.x <= node.x + kNodeWidth &&
            graphMouse.y >= node.y && graphMouse.y <= node.y + VisualScriptGraph::GetNodeHeight(node)) {
            mouseOverNode = true;
            break;
        }
    }
    if (canvasHovered && !executionLocked_ && !mouseOverCommentChrome && !mouseOverNode && nodeDragAnchorId_ == 0 && commentResizeId_ == 0 && !ImGui::IsAnyItemActive() &&
        !canvasPanning_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        marqueeSelecting_ = true;
        marqueeAdditive_ = io.KeyShift || io.KeyCtrl;
        marqueeInitialSelection_ = selectedNodeIds_;
        marqueeInitialComments_ = selectedCommentIds_;
        marqueeStartX_ = graphMouse.x;
        marqueeStartY_ = graphMouse.y;
    }
    if (marqueeSelecting_) {
        selectedNodeIds_ = marqueeAdditive_ ? marqueeInitialSelection_ : std::vector<int>{};
        selectedCommentIds_ = marqueeAdditive_ ? marqueeInitialComments_ : std::vector<int>{};
        const float left = (std::min)(marqueeStartX_, graphMouse.x);
        const float right = (std::max)(marqueeStartX_, graphMouse.x);
        const float top = (std::min)(marqueeStartY_, graphMouse.y);
        const float bottom = (std::max)(marqueeStartY_, graphMouse.y);
        const ImVec2 selectionDelta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
        if (selectionDelta.x != 0.0f || selectionDelta.y != 0.0f) {
            for (const VisualScriptNode& node : graph.GetNodes()) {
                if (node.x <= right && node.x + kNodeWidth >= left &&
                    node.y <= bottom && node.y + VisualScriptGraph::GetNodeHeight(node) >= top && !IsNodeSelected(node.id)) {
                    selectedNodeIds_.push_back(node.id);
                }
            }
        }
        if (selectionDelta.x != 0 || selectionDelta.y != 0) {
            for (const auto& frame : graph.GetCommentFrames()) {
                if (frame.x >= left && frame.y >= top && frame.x + frame.width <= right && frame.y + frame.height <= bottom &&
                    std::find(selectedCommentIds_.begin(),selectedCommentIds_.end(),frame.id)==selectedCommentIds_.end()) { selectedCommentIds_.push_back(frame.id); }
            }
        }
        selectedNodeId_ = selectedNodeIds_.empty() ? 0 : selectedNodeIds_.back();
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { marqueeSelecting_ = false; }
    }

    for (const VisualScriptLink& link : graph.GetLinks()) {
        const VisualScriptNode* source = graph.FindNode(link.sourceNodeId);
        const VisualScriptNode* target = graph.FindNode(link.targetNodeId);
        if (source == nullptr || target == nullptr) {
            continue;
        }
        const auto& outputPins = VisualScriptGraph::GetOutputPins(*source);
        if (link.sourcePinIndex < 0 ||
            link.sourcePinIndex >= static_cast<int>(outputPins.size())) {
            continue;
        }
        const ImVec2 start = GetOutputPosition(
            *source, link.sourcePinIndex, origin.x, origin.y, canvasZoom_);
        const ImVec2 end = GetInputPosition(
            *target, link.targetPinIndex, origin.x, origin.y, canvasZoom_);
        drawList->AddBezierCubic(
            start, ImVec2(start.x + 75.0f * canvasZoom_, start.y),
            ImVec2(end.x - 75.0f * canvasZoom_, end.y), end,
            GetPinColor(outputPins[link.sourcePinIndex].type), (std::max)(1.0f, 3.0f * canvasZoom_));
        if (const auto it = linkTraceHighlights_.find(link.id); it != linkTraceHighlights_.end()) {
            drawList->AddBezierCubic(start, ImVec2(start.x + 75.0f * canvasZoom_, start.y),
                ImVec2(end.x - 75.0f * canvasZoom_, end.y), end,
                IM_COL32(255, 215, 110, static_cast<int>(230.0f * it->second)),
                (std::max)(1.5f, 4.5f * canvasZoom_));
        }
    }

    // A selected transition exposes its logical destination without adding an execution cycle.
    for (const auto& n : graph.GetNodes())
        if (n.type == VisualScriptNodeType::ChangeState && IsNodeSelected(n.id) &&
            graph.FindInputLink(n.id, 1) == nullptr) {
            if (const auto* state = VisualScriptRuntime::ResolveState(graph, n.stringValue)) {
                const ImVec2 start{origin.x + (n.x + 130) * canvasZoom_,
                                   origin.y + n.y * canvasZoom_};
                const ImVec2 end{origin.x + (state->x + 130) * canvasZoom_,
                                 origin.y + (state->y + 30) * canvasZoom_};
                drawList->AddBezierCubic(start, {start.x, start.y - 80 * canvasZoom_},
                                         {end.x, end.y + 80 * canvasZoom_}, end,
                                         IM_COL32(90, 175, 140, 160), 1.5f);
                drawList->AddCircleFilled(end, 4 * canvasZoom_, IM_COL32(90, 210, 160, 200));
            }
        }

    if (const VisualScriptNode* draggingSource = graph.FindNode(draggingSourceNodeId_)) {
        const auto& pins = draggingSourceIsInput_ ? VisualScriptGraph::GetInputPins(*draggingSource) : VisualScriptGraph::GetOutputPins(*draggingSource);
        if (draggingSourcePinIndex_ >= 0 && draggingSourcePinIndex_ < static_cast<int>(pins.size())) {
            const ImVec2 anchor = draggingSourceIsInput_ ? GetInputPosition(*draggingSource, draggingSourcePinIndex_, origin.x, origin.y, canvasZoom_) :
                GetOutputPosition(*draggingSource, draggingSourcePinIndex_, origin.x, origin.y, canvasZoom_);
            const ImVec2 start = draggingSourceIsInput_ ? mouse : anchor;
            const ImVec2 end = draggingSourceIsInput_ ? anchor : mouse;
            drawList->AddBezierCubic(start, ImVec2(start.x + 75.0f * canvasZoom_, start.y),
                ImVec2(end.x - 75.0f * canvasZoom_, end.y), end,
                GetPinColor(pins[draggingSourcePinIndex_].type), (std::max)(1.0f, 3.0f * canvasZoom_));
        }
    }

    for (VisualScriptNode& node : graph.GetNodes()) {
        DrawNode(*component, node, origin.x, origin.y);
    }
    // Submit a capture item only over unused node body space, after controls
    // and sockets have claimed their input. Keep it alive for the whole drag.
    if (nodeBodyDragCapture_ || (canvasHovered && mouseOverNode && !mouseOverCommentChrome && nodeDragAnchorId_ == 0 && commentResizeId_ == 0 && !marqueeSelecting_ &&
        !canvasPanning_ && !ImGui::IsAnyItemHovered() && !ImGui::IsAnyItemActive() &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
        ImGui::SetCursorScreenPos(canvasTopLeft);
        ImGui::InvisibleButton("NodeBodyGroupDrag", canvasAvailable);
        if (ImGui::IsItemActivated()) {
            nodeBodyDragCapture_ = true;
            for (auto it = graph.GetNodes().rbegin(); it != graph.GetNodes().rend(); ++it) {
                if (graphMouse.x < it->x || graphMouse.x > it->x + kNodeWidth ||
                    graphMouse.y < it->y || graphMouse.y > it->y + VisualScriptGraph::GetNodeHeight(*it)) { continue; }
                if (io.KeyCtrl || io.KeyShift) { SelectNode(it->id, true, io.KeyCtrl); }
                else if (!IsNodeSelected(it->id)) { SelectNode(it->id); }
                if (!executionLocked_ && IsNodeSelected(it->id)) { BeginNodeDrag(graph, it->id); }
                break;
            }
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { nodeBodyDragCapture_ = false; }
    }
    if (marqueeSelecting_) {
        const ImVec2 start(origin.x + marqueeStartX_ * canvasZoom_, origin.y + marqueeStartY_ * canvasZoom_);
        const ImVec2 first((std::min)(start.x, mouse.x), (std::min)(start.y, mouse.y));
        const ImVec2 last((std::max)(start.x, mouse.x), (std::max)(start.y, mouse.y));
        drawList->AddRectFilled(first, last, ImGui::GetColorU32(ImGuiCol_TextSelectedBg));
        drawList->AddRect(first, last, ImGui::GetColorU32(ImGuiCol_CheckMark));
    }
    const bool canvasFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    if (canvasFocused && !io.WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        if (commentResizeId_ != 0) {
            graph = nodeDragStartGraph_; commentResizeId_ = 0; nodeDragChanged_ = false;
        } else if (nodeDragAnchorId_ != 0) {
            graph = nodeDragStartGraph_;
            nodeDragAnchorId_ = 0;
            nodeDragChanged_ = false;
            nodeDragSelection_.clear();
        } else if (marqueeSelecting_) {
            selectedNodeIds_ = marqueeInitialSelection_;
            selectedCommentIds_ = marqueeInitialComments_;
            selectedNodeId_ = selectedNodeIds_.empty() ? 0 : selectedNodeIds_.back();
            marqueeSelecting_ = false;
        } else {
            ClearSelection();
        }
        draggingSourceNodeId_ = 0;
    }
    if (nodeDragAnchorId_ != 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (nodeDragChanged_) { PushUndo(nodeDragStartGraph_); }
        nodeDragAnchorId_ = 0;
        nodeDragChanged_ = false;
        nodeDragSelection_.clear();
    }
    if (canvasFocused && !io.WantTextInput && !ImGui::IsAnyItemActive() && nodeDragAnchorId_ == 0 && commentResizeId_ == 0 && !marqueeSelecting_ &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
        if (EditorCommands::Pressed("vs.breakpoint")) {
            const bool enabled = std::any_of(selectedNodeIds_.begin(), selectedNodeIds_.end(),
                [&](int id) { return !component->HasBreakpoint(id,activeGraphId_); });
            for (int id : selectedNodeIds_) { component->SetBreakpoint(id, enabled,activeGraphId_); }
        }
        if (!executionLocked_) {
        if (EditorCommands::Pressed("vs.delete")) { deleteSelectionRequested_ = true; }
        if (EditorCommands::Pressed("vs.selectAll")) {
            ClearSelection();
            for (const VisualScriptNode& node : graph.GetNodes()) { SelectNode(node.id, true); }
            for (const auto& frame : graph.GetCommentFrames()) { selectedCommentIds_.push_back(frame.id); }
        }
        if (EditorCommands::Pressed("vs.copy")) { CopySelectedNodes(graph); }
        if (EditorCommands::Pressed("vs.cut") && !SelectionEmpty()) {
            CopySelectedNodes(graph);
            deleteSelectionRequested_ = true;
        }
        if (EditorCommands::Pressed("vs.paste")) { PasteNodes(graph); }
        if (EditorCommands::Pressed("vs.duplicate")) { duplicateSelectionRequested_ = true; }
        if (EditorCommands::Pressed("vs.group")) { CreateCommentFrame(graph, true, 40, 40); }
        if (EditorCommands::Pressed("vs.arrange")) { arrangeSelectionRequested_ = true; }
        if (EditorCommands::Pressed("edit.undo")) { undoRequested_=true; }
        if (EditorCommands::Pressed("edit.redo")) { redoRequested_=true; }
        if (EditorCommands::Pressed("file.save")) {
            status_ = component->SaveGraph() ? "Visual Scriptを保存しました。" : component->GetLastError();
        }
    }
    }
    if (!executionLocked_ && nodeDragAnchorId_ == 0 && commentResizeId_ == 0 && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
        if (tabSearchRequested || (canvasHovered && !mouseOverCommentChrome && !mouseOverNode && !ImGui::IsAnyItemHovered() &&
            !ImGui::IsAnyItemActive() && ImGui::IsMouseReleased(ImGuiMouseButton_Right))) {
            const float x = canvasHovered ? graphMouse.x : (canvasTopLeft.x + canvasAvailable.x * 0.5f - origin.x) / canvasZoom_;
            const float y = canvasHovered ? graphMouse.y : (canvasTopLeft.y + canvasAvailable.y * 0.5f - origin.y) / canvasZoom_;
            RequestNodeSearch(graph, x, y, mouse.x, mouse.y);
        }
        if (draggingSourceNodeId_ != 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            if (canvasHovered && !mouseOverCommentChrome && !mouseOverNode && !ImGui::IsAnyItemHovered()) {
                RequestNodeSearch(graph, graphMouse.x, graphMouse.y, mouse.x, mouse.y,
                    draggingSourceNodeId_, draggingSourcePinIndex_, draggingSourceIsInput_);
            } else {
                status_ = connectionHint_.empty() ? "接続をキャンセルしました。" : connectionHint_;
            }
            draggingSourceNodeId_ = 0;
        }
    }
    if (groupSelectionRequested_) { groupSelectionRequested_ = false; CreateCommentFrame(graph, true, 40, 40); }
    // Mutations are deferred until all nodes have finished submitting their UI.
    if (duplicateSelectionRequested_) {
        duplicateSelectionRequested_ = false;
        DuplicateSelectedNodes(graph);
    }
    if (exampleNodeRequested_ != 0) {
        const int anchor = std::exchange(exampleNodeRequested_, 0);
        const VisualScriptGraph before = graph;
        std::vector<int> added;
        std::string message;
        if (NodeExamples::Insert(graph, anchor, added, message)) {
            PushUndo(before);
            selectedNodeIds_ = added;
            selectedNodeId_ = added.empty() ? 0 : added.back();
            status_ = message.empty() ? "使用例を置きました。Ctrl+Zで取り消せます。" : message + " Ctrl+Zで取り消せます。";
        } else {
            status_ = message;
        }
    }
    if (arrangeSelectionRequested_) {
        arrangeSelectionRequested_ = false;
        ArrangeNodes(graph);
    }
    if (deleteSelectionRequested_) {
        deleteSelectionRequested_ = false;
        DeleteSelectedNodes(graph);
    }
    ImGui::SetCursorScreenPos(
        ImVec2(origin.x + canvasWidth, origin.y + canvasHeight));
    ImGui::Dummy(ImVec2(1.0f, 1.0f));
    ImGui::SetWindowFontScale(1.0f);
    ImGui::GetStyle() = unscaledStyle;
    ImGui::EndChild();
    if(!executionLocked_&&component->GetAssetManager()&&ImGui::BeginDragDropTarget()){
        if(const auto* payload=ImGui::AcceptDragDropPayload("CG2_ASSET_GUID"))if(payload->DataSize>0&&payload->DataSize<256){
            const std::string guid(static_cast<const char*>(payload->Data));const auto* record=component->GetAssetManager()->FindAsset(guid);
            if(record&&record->type==AssetType::VisualScript)behaviorDropGuid_=guid;
            else status_="目的別処理を含むVisual Scriptをドロップしてください。";
        }
        ImGui::EndDragDropTarget();
    }
    if(undoRequested_||redoRequested_){const bool redo=redoRequested_;undoRequested_=redoRequested_=false;if(redo)Redo(graph);else Undo(graph);ImGui::End();return;}
    DrawAddNodeMenu(graph);
    DrawCommentFrameMenu(graph);
    // Keep the picker outside the scaled canvas so it stays readable at 25% zoom.
    const bool openKeyPicker = openKeyPickerRequested_;
    if (openKeyPicker) {
        ImGui::OpenPopup("VisualScriptKeyPicker");
        openKeyPickerRequested_ = false;
    }
    ImGui::BeginDisabled(executionLocked_);
    DrawKeyPicker(graph, openKeyPicker);
    ImGui::EndDisabled();
    if (!connectionHint_.empty()) {
        ImGui::BeginTooltip(); ImGui::TextUnformatted(connectionHint_.c_str()); ImGui::EndTooltip();
    } else { DrawPinValueTooltip(*component); }
    ImGui::End();
#else
    (void)selectedGameObject;(void)file;(void)name;(void)identity;
#endif
}

void VisualScriptEditor::DrawNode(
    VisualScriptComponent& component,
    VisualScriptNode& node,
    float originX,
    float originY) {
#ifdef USE_IMGUI
    ImGui::PushID(node.id);
    const float zoom = canvasZoom_;
    const float nodeHeight=VisualScriptGraph::GetNodeHeight(node);
    const ImVec2 position(originX + node.x * zoom, originY + node.y * zoom);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const auto& categoryStyle = GetNodeCategoryStyle(node.type);
    const ImU32 headerColor = ImGui::GetColorU32(categoryStyle.header);
    drawList->AddRectFilled(
        position, ImVec2(position.x + kNodeWidth * zoom, position.y + nodeHeight * zoom),
        ImGui::GetColorU32(ImGuiCol_FrameBg), 7.0f * zoom);
    drawList->AddRectFilled(
        position, ImVec2(position.x + kNodeWidth * zoom, position.y + 30.0f * zoom),
        headerColor, 7.0f * zoom);
    drawList->AddRectFilled(ImVec2(position.x + 2.0f * zoom, position.y + 7.0f * zoom),
        ImVec2(position.x + 5.0f * zoom, position.y + 23.0f * zoom),
        ImGui::GetColorU32(categoryStyle.accent), 1.0f * zoom);
    drawList->AddRect(
        position, ImVec2(position.x + kNodeWidth * zoom, position.y + nodeHeight * zoom),
        IsNodeSelected(node.id)
        ? IM_COL32(255, 170, 55, 255)
        : ImGui::GetColorU32(ImGuiCol_Border),
        7.0f * zoom, 0, (IsNodeSelected(node.id) ? 2.5f : 1.0f) * zoom);
    if (const auto changed = authoringHighlights_.find(node.id); changed != authoringHighlights_.end()) {
        drawList->AddRect(ImVec2(position.x - 4.0f * zoom,position.y - 4.0f * zoom),
            ImVec2(position.x + (kNodeWidth + 4.0f) * zoom,position.y + (nodeHeight + 4.0f) * zoom),
            changed->second == 1 ? IM_COL32(100,220,150,255) : IM_COL32(110,170,235,255),9.0f * zoom,0,(std::max)(1.0f,2.0f * zoom));
    }
    if (const auto it = nodeTraceHighlights_.find(node.id); it != nodeTraceHighlights_.end()) {
        drawList->AddRect(ImVec2(position.x - 2.0f * zoom, position.y - 2.0f * zoom),
            ImVec2(position.x + (kNodeWidth + 2.0f) * zoom, position.y + (nodeHeight + 2.0f) * zoom),
            IM_COL32(255, 215, 110, static_cast<int>(230.0f * it->second)), 9.0f * zoom, 0,
            (std::max)(1.0f, 2.0f * zoom));
    }
    if (node.type == VisualScriptNodeType::EventState &&
        component.GetCurrentStateId() == node.stringValue) {
        drawList->AddRect(
            ImVec2(position.x - 3 * zoom, position.y - 3 * zoom),
            ImVec2(position.x + (kNodeWidth + 3) * zoom, position.y + (nodeHeight + 3) * zoom),
            IM_COL32(90, 210, 160, 255), 9 * zoom, 0, 3 * zoom);
    }
    if (component.HasBreakpoint(node.id,activeGraphId_)) {
        drawList->AddCircleFilled(ImVec2(position.x + (kNodeWidth - 13.0f) * zoom, position.y + 15.0f * zoom), 6.0f * zoom, IM_COL32(240,65,65,255));
    }
    const GameObject* owner = component.GetOwner();
    const auto session = owner != nullptr && owner->GetScene() != nullptr ? owner->GetScene()->GetGameSession() : nullptr;
    if (session != nullptr && session->IsPaused() && session->GetStoppedOwnerId() == owner->GetId() && session->GetStoppedGraphId()==activeGraphId_ && session->GetStoppedNodeId() == node.id) {
        drawList->AddRect(ImVec2(position.x - 5.0f * zoom, position.y - 5.0f * zoom),
            ImVec2(position.x + (kNodeWidth + 5.0f) * zoom, position.y + (nodeHeight + 5.0f) * zoom),
            IM_COL32(80,205,255,255), 10.0f * zoom, 0, 3.0f * zoom);
    }
    const auto* runtimeError = component.GetLastRuntimeError();
    if (runtimeError != nullptr && runtimeError->graphId==activeGraphId_ && runtimeError->hasNode && runtimeError->nodeId == node.id && runtimeError->nodeType == node.type) {
        drawList->AddRect(ImVec2(position.x - 2.0f * zoom, position.y - 2.0f * zoom),
            ImVec2(position.x + (kNodeWidth + 2.0f) * zoom, position.y + (nodeHeight + 2.0f) * zoom),
            IM_COL32(245,85,75,255), 9.0f * zoom, 0, (std::max)(1.5f, 3.0f * zoom));
    }
    drawList->AddText(ImVec2(position.x + 9.0f * zoom, position.y + 7.0f * zoom), IM_COL32_WHITE,
                      (MaterialNodes::IsNode(node.type) && editMode_ != EditMode::Detailed
                           ? MaterialNodes::FriendlyName(node.type)
                           : node.name.c_str()));

    ImGui::SetCursorScreenPos(position);
    ImGui::InvisibleButton("NodeHeader", ImVec2(kNodeWidth * zoom, 30.0f * zoom));
    if (ImGui::IsItemClicked()) {
        const ImGuiIO& io = ImGui::GetIO();
        if (io.KeyCtrl || io.KeyShift) { SelectNode(node.id, true, io.KeyCtrl); }
        else if (!IsNodeSelected(node.id)) { SelectNode(node.id); }
    }
    if(node.type==VisualScriptNodeType::CallFunction&&ImGui::IsItemHovered()&&ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { NavigateGraph(node.functionId); }
    if(node.type==VisualScriptNodeType::RunBehavior&&ImGui::IsItemHovered()&&ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)){
        if(node.behaviorAsset.empty())NavigateGraph(node.behaviorId);
        else if(!component.CustomizationJson().empty()&&!executionLocked_){behaviorCopyNode_=node.id;behaviorCopyGraph_=ActiveGraph(component.GetGraph()).GetGraphId();}
        else if(component.GetGraph().FindGraph(node.behaviorAsset+":"+node.behaviorId))NavigateGraph(node.behaviorAsset+":"+node.behaviorId);
        else{behaviorOpenAsset_=node.behaviorAsset;behaviorOpenGraph_=node.behaviorId;}
    }
    if (!executionLocked_ && ImGui::IsItemActivated() && IsNodeSelected(node.id)) {
        BeginNodeDrag(ActiveGraph(component.GetGraph()), node.id);
    }
    if (ImGui::IsItemHovered())
        if (const auto* entry = VisualScriptGraph::FindNodeCatalogEntry(node.type)) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 360);
            ImGui::TextUnformatted(entry->description);
            if (const auto* example = NodeExamples::Find(node.type)) {
                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.55f, 0.85f, 0.55f, 1.0f), "%s", example->summary.c_str());
                ImGui::TextDisabled("右クリックの「使用例をこのグラフに追加」で、この例をそのまま置けます。");
            }
            if (editMode_ == EditMode::Detailed)
                ImGui::TextDisabled("%s / #%d", VisualScriptGraph::GetNodeTypeName(node.type),
                                    node.id);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    if (ImGui::BeginPopupContextItem("VisualScriptNodeContext")) {
        if (editMode_ == EditMode::Simple &&
            ImGui::MenuItem("値のピンを表示", nullptr, expandedPins_.contains(node.id))) {
            if (!expandedPins_.erase(node.id))
                expandedPins_.insert(node.id);
        }
        if (node.type == VisualScriptNodeType::CallFunction && ImGui::MenuItem("中の処理を開く"))
            NavigateGraph(node.functionId);
        if (!IsNodeSelected(node.id)) { SelectNode(node.id); }
        if (ImGui::MenuItem("ブレークポイント", "F9", component.HasBreakpoint(node.id,activeGraphId_))) { component.ToggleBreakpoint(node.id,activeGraphId_); }
        ImGui::BeginDisabled(executionLocked_);
        if(ImGui::BeginMenu("設定として公開")){
            for(const auto& parameter:VisualScriptAuthoring::GetParameters(node.type))if(parameter.valueType=="float")if(ImGui::MenuItem(parameter.displayName.c_str())){
                publishNode_=publishTarget_=node.id;publishGraph_=activeGraphId_;publishField_=parameter.id;
                publishName_.fill(0);std::copy_n(parameter.displayName.data(),(std::min)(parameter.displayName.size(),publishName_.size()-1),publishName_.data());publishDescription_.fill(0);publishMetadata_={};
            }ImGui::EndMenu();
        }
        if (NodeExamples::Find(node.type) != nullptr && ImGui::MenuItem("使用例をこのグラフに追加")) { exampleNodeRequested_ = node.id; }
        if (ImGui::MenuItem("コピー", "Ctrl+C")) { CopySelectedNodes(ActiveGraph(component.GetGraph())); }
        if (ImGui::MenuItem("複製", "Ctrl+D")) { duplicateSelectionRequested_ = true; }
        if (ImGui::MenuItem("グループ化", "Ctrl+G", false, !selectedNodeIds_.empty())) { groupSelectionRequested_ = true; }
        if (ImGui::MenuItem("選択ノードを関数化",nullptr,false,!selectedNodeIds_.empty())) { extractRequested_=true; }
        if (ImGui::MenuItem("整頓", "Ctrl+L")) { arrangeSelectionRequested_ = true; }
        if (ImGui::MenuItem("選択ノードを削除", "Delete")) { deleteSelectionRequested_ = true; }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    VisualScriptGraph& graph = ActiveGraph(component.GetGraph());
    const auto& inputPins = VisualScriptGraph::GetInputPins(node);
    const auto& outputPins = VisualScriptGraph::GetOutputPins(node);
    for (int index = 0; index < static_cast<int>(inputPins.size()); ++index) {
        if (!ShowPin(graph, node, index, true))
            continue;
        const ImVec2 pin = GetInputPosition(node, index, originX, originY, zoom);
        DrawPinSocket(component, node, index, true, originX, originY);
        ImGui::SetCursorScreenPos(ImVec2(pin.x + 9.0f * zoom, pin.y - 10.0f * zoom));
        ImGui::SetNextItemWidth(145.0f * zoom);
        ImGui::BeginDisabled(executionLocked_);
        DrawInputSelector(graph, node, index);
        ImGui::EndDisabled();
    }
    for (int index = 0; index < static_cast<int>(outputPins.size()); ++index) {
        if (!ShowPin(graph, node, index, false))
            continue;
        const ImVec2 pin = GetOutputPosition(node, index, originX, originY, zoom);
        const ImVec2 textSize = ImGui::CalcTextSize(outputPins[index].name);
        drawList->AddText(
            ImVec2(pin.x - textSize.x - 10.0f * zoom, pin.y - 8.0f * zoom),
            IM_COL32(225, 225, 225, 255), outputPins[index].name);
        DrawPinSocket(component, node, index, false, originX, originY);
    }

    const float propertyY = position.y + (65.0f +
        static_cast<float>((std::max)(inputPins.size(), outputPins.size())) *
        kPinSpacing) * zoom;
    const auto setPropertyCursor = [&](float offsetY) {
        // SetCursorScreenPosの次の項目が改行すると、ImGuiはChildの左端へ
        // X座標を戻す。ノード内の各行へ座標を明示して枠外への移動を防ぐ。
        ImGui::SetCursorScreenPos(
            ImVec2(position.x + 10.0f * zoom, propertyY + offsetY * zoom));
    };
    const float propertyWidth = (kNodeWidth - 20.0f) * zoom;
    const float playerFieldWidth = 56.0f * zoom;
    // Which player's pad an input node reads. Player 1 also has the keyboard and mouse.
    const auto playerField = [&] {
        const VisualScriptGraph before = graph;
        const char* players[] = {"P1", "P2", "P3", "P4"};
        ImGui::SetNextItemWidth(playerFieldWidth);
        if (ImGui::Combo("###Player", &node.player, players, 4)) {
            PushUndo(before);
        }
    };
    const auto recordActivation = [&](const VisualScriptGraph& before) {
        if (ImGui::IsItemActivated()) {
            PushUndo(before);
        }
    };
    const auto drawVariableSelector = [&](VisualScriptValueType type) {
        setPropertyCursor(0.0f);
        ImGui::SetNextItemWidth(propertyWidth);
        const char* preview = node.stringValue.empty()
            ? "変数を選択"
            : node.stringValue.c_str();
        if (ImGui::BeginCombo("###VariableName", preview)) {
            for(bool global:{false,true}) {
                if(global&&activeGraphId_=="main")continue;
                const auto& variables=global?component.GetGraph().GetVariables():graph.GetVariables();
                for(const auto& variable:variables)if(variable.type==type) {
                    const std::string label=(activeGraphId_=="main"?"":global?"共有 / ":"ローカル / ")+variable.name;
                    if(ImGui::Selectable(label.c_str(),node.stringValue==variable.name&&node.graphVariable==global)) { PushUndo(graph);node.stringValue=variable.name;node.graphVariable=global; }
                }
            }
            ImGui::EndCombo();
        }
    };
    ImGui::BeginDisabled(executionLocked_);
    if(node.type==VisualScriptNodeType::RunBehavior) {
        DrawBehaviorNode(component,node,propertyWidth,setPropertyCursor);
    } else if(node.type==VisualScriptNodeType::ReleaseHeldPostEffects) {
        setPropertyCursor(0);ImGui::SetNextItemWidth(propertyWidth);const auto before=graph;
        ImGui::DragFloat("解除する秒数",&node.floatValue,.01f,0,86400,"%.2f",ImGuiSliderFlags_AlwaysClamp);recordActivation(before);
    } else if(node.type==VisualScriptNodeType::EventTyped||node.type==VisualScriptNodeType::SendTyped||node.type==VisualScriptNodeType::ExplainCondition){
        const auto before=graph;if(CoauthorNodeUI::Draw(component,graph,node,propertyWidth,setPropertyCursor,commonAssetRequest_,status_))PushUndo(before);
    } else if (PostNodes::IsNode(node.type)) {
        const auto before = graph;
        if (PostNodes::Draw(node, component.GetAssetManager(), propertyWidth, setPropertyCursor,
                            static_cast<int>(editMode_)))
            PushUndo(before);
    } else if (MaterialNodes::IsNode(node.type)) {
        const auto before = graph;
        auto* materialOwner = component.GetOwner();
        // Resolve only references whose value is known without running any graph.
        // Dynamic targets use an explicit candidate material, never Self's unrelated fields.
        if (const auto* link =
                graph.FindInputLink(node.id, MaterialNodes::IsGet(node.type) ? 0 : 1)) {
            const auto* source = graph.FindNode(link->sourceNodeId);
            if (!source || source->type != VisualScriptNodeType::Self) {
                auto* targetScene = materialOwner ? materialOwner->GetScene() : nullptr;
                materialOwner =
                    source && source->type == VisualScriptNodeType::FindGameObject && targetScene
                        ? targetScene->FindGameObject(source->stringValue)
                        : nullptr;
            }
        }
        auto* materialAssets = component.GetAssetManager();
        if (DrawMaterialNode(
                node, materialAssets,
                materialOwner ? materialOwner->GetComponent<ModelRendererComponent>() : nullptr,
                propertyWidth, setPropertyCursor, &graph, static_cast<int>(editMode_), &status_))
            PushUndo(before);
    } else
        switch (node.type) {
        case VisualScriptNodeType::EventState: {
            setPropertyCursor(0);
            std::array<char, 129> text{};
            std::snprintf(text.data(), text.size(), "%s", node.name.c_str());
            ImGui::SetNextItemWidth(propertyWidth);
            const auto beforeName = graph;
            if (ImGui::InputText("名前###StateName", text.data(), text.size()))
                node.name = text.data();
            recordActivation(beforeName);
            setPropertyCursor(30);
            if (ImGui::RadioButton("初期状態###InitialState", node.key == 1)) {
                PushUndo(graph);
                for (auto& n : graph.GetNodes())
                    if (n.type == VisualScriptNodeType::EventState)
                        n.key = n.id == node.id ? 1 : 0;
            }
            setPropertyCursor(58);
            const auto beforeControls = graph;
            ImGui::Checkbox("移動操作を許可###StateControls", &node.boolValue);
            recordActivation(beforeControls);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(
                    "無効にすると共通移動の移動・ジャンプ・ダッシュ要求を止めます。上昇も止めますが、重力や水平方向の外力は継続します。");
            setPropertyCursor(88);
            ImGui::TextDisabled("ID: %.24s", node.stringValue.c_str());
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s\n名前を変更してもIDは維持します。", node.stringValue.c_str());
            break;
        }
        case VisualScriptNodeType::ChangeState:
        case VisualScriptNodeType::IsState: {
            setPropertyCursor(0);
            const auto* selected =
                VisualScriptRuntime::ResolveState(component.GetGraph(), node.stringValue);
            ImGui::SetNextItemWidth(propertyWidth);
            if (ImGui::BeginCombo("###StateTarget",
                                  selected ? selected->name.c_str() : node.stringValue.c_str())) {
                for (const auto& state : component.GetGraph().GetNodes())
                    if (state.type == VisualScriptNodeType::EventState) {
                        const auto label = state.name + "##" + state.stringValue;
                        if (ImGui::Selectable(label.c_str(),
                                              state.stringValue == node.stringValue)) {
                            PushUndo(graph);
                            node.stringValue = state.stringValue;
                        }
                    }
                ImGui::EndCombo();
            }
            setPropertyCursor(30);
            std::array<char, 129> text{};
            std::snprintf(text.data(), text.size(), "%s", node.stringValue.c_str());
            ImGui::SetNextItemWidth(propertyWidth);
            const auto before = graph;
            if (ImGui::InputText("状態ID/名前###StateKey", text.data(), text.size()))
                node.stringValue = text.data();
            recordActivation(before);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("別の対象を接続する場合は、その対象の状態IDか名前を指定します。");
            if (node.type == VisualScriptNodeType::ChangeState) {
                setPropertyCursor(60);
                const auto beforePriority = graph;
                ImGui::SetNextItemWidth(propertyWidth);
                ImGui::DragFloat("優先度###StatePriority", &node.floatValue, 1, 0, 1000, "%.0f",
                                 ImGuiSliderFlags_AlwaysClamp);
                recordActivation(beforePriority);
            }
            if (selected && activeGraphId_ == "main") {
                setPropertyCursor(90);
                if (ImGui::SmallButton("状態ノードへ移動###FocusStateTarget"))
                    RequestNodeFocus(graph, selected->id);
            }
            break;
        }
        case VisualScriptNodeType::GetCharacterFloat:
        case VisualScriptNodeType::SetCharacterFloat:
        case VisualScriptNodeType::GetCharacterBoolean:
        case VisualScriptNodeType::SetCharacterBoolean:
        case VisualScriptNodeType::GetPlayerCameraFloat:
        case VisualScriptNodeType::SetPlayerCameraFloat:
        case VisualScriptNodeType::GetPlayerCameraBoolean:
        case VisualScriptNodeType::SetPlayerCameraBoolean: {
            const bool camera = node.type == VisualScriptNodeType::GetPlayerCameraFloat ||
                                node.type == VisualScriptNodeType::SetPlayerCameraFloat ||
                                node.type == VisualScriptNodeType::GetPlayerCameraBoolean ||
                                node.type == VisualScriptNodeType::SetPlayerCameraBoolean;
            const bool boolean = node.type == VisualScriptNodeType::GetCharacterBoolean ||
                                 node.type == VisualScriptNodeType::SetCharacterBoolean ||
                                 node.type == VisualScriptNodeType::GetPlayerCameraBoolean ||
                                 node.type == VisualScriptNodeType::SetPlayerCameraBoolean;
            const bool setter = node.type == VisualScriptNodeType::SetCharacterFloat ||
                                node.type == VisualScriptNodeType::SetCharacterBoolean ||
                                node.type == VisualScriptNodeType::SetPlayerCameraFloat ||
                                node.type == VisualScriptNodeType::SetPlayerCameraBoolean;
            std::vector<std::pair<std::string, std::string>> fields;
            const auto collect = [&]<class T>() {
                if (boolean) {
                    for (const auto& f : T::Bools())
                        fields.emplace_back(f.id, f.label);
                } else {
                    for (const auto& f : T::Floats())
                        fields.emplace_back(f.id, f.label);
                }
            };
            if (camera)
                collect.operator()<PlayerCameraSettings>();
            else
                collect.operator()<CharacterMotorSettings>();
            if (!boolean) {
                if (camera)
                    fields.emplace_back("mode", "種類（0:見下ろし 1:横 2:三人称 3:一人称）");
                else {
                    fields.emplace_back("plane", "平面（0:XY 1:XZ）");
                    fields.emplace_back("reference", "基準（0:ワールド 1:カメラ 2:向き）");
                    fields.emplace_back("extraJumps", "空中ジャンプ回数");
                }
            }
            std::string label = node.stringValue;
            for (const auto& f : fields)
                if (f.first == node.stringValue)
                    label = f.second;
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            if (ImGui::BeginCombo("設定項目###ControllerProperty", label.c_str())) {
                for (const auto& [id, text] : fields)
                    if (ImGui::Selectable((text + "###" + id).c_str(), id == node.stringValue)) {
                        PushUndo(graph);
                        node.stringValue = id;
                    }
                ImGui::EndCombo();
            }
            if (setter) {
                setPropertyCursor(32);
                const auto before = graph;
                if (boolean)
                    ImGui::Checkbox("値###ControllerPropertyValue", &node.boolValue);
                else {
                    ImGui::SetNextItemWidth(propertyWidth);
                    ImGui::DragFloat("値###ControllerPropertyValue", &node.floatValue, .01f);
                }
                recordActivation(before);
            }
            break;
        }
        case VisualScriptNodeType::SetCharacterMove:
        case VisualScriptNodeType::AddCharacterKnockback: {
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            const auto before = graph;
            ImGui::DragFloat3("既定のXYZ###MotorVector", &node.vectorValue.x, .05f);
            recordActivation(before);
            if (node.type == VisualScriptNodeType::SetCharacterMove) {
                setPropertyCursor(30);
                const auto beforeRun = graph;
                ImGui::Checkbox("走る###MotorRun", &node.boolValue);
                recordActivation(beforeRun);
            }
            break;
        }
        case VisualScriptNodeType::RequestCharacterJump:
        case VisualScriptNodeType::SetCharacterJumpHeld:
        case VisualScriptNodeType::SetCharacterControls: {
            setPropertyCursor(0);
            const auto before = graph;
            ImGui::Checkbox(node.type == VisualScriptNodeType::SetCharacterControls
                                ? "操作を有効###MotorBool"
                                : "押し続ける###MotorBool",
                            &node.boolValue);
            recordActivation(before);
            break;
        }

        case VisualScriptNodeType::CallFunction:
        case VisualScriptNodeType::FunctionEntry:
        case VisualScriptNodeType::FunctionReturn: {
            setPropertyCursor(0);
            const auto* fn = document_ ? document_->FindFunction(node.functionId) : nullptr;
            ImGui::TextDisabled(node.functionPure    ? "計算関数"
                                : fn && fn->subgraph ? "処理セット"
                                                     : "同期実行関数");
            if (node.type == VisualScriptNodeType::CallFunction) {
                setPropertyCursor(24);
                ImGui::TextDisabled("見出しをダブルクリックで開く");
                setPropertyCursor(50);
                if (ImGui::Button("中の処理を開く###OpenProcessSet"))
                    NavigateGraph(node.functionId);
                float offset = 80;
                for (auto& port : node.functionInputs) {
                    if (port.type == VisualScriptValueType::GameObject)
                        continue;
                    setPropertyCursor(offset);
                    ImGui::TextUnformatted(port.name.c_str());
                    offset += 22;
                    setPropertyCursor(offset);
                    offset += 30;
                    ImGui::SetNextItemWidth(propertyWidth);
                    ImGui::PushID(port.id.c_str());
                    const auto before = graph;
                    bool changed = false;
                    if (port.type == VisualScriptValueType::Boolean)
                        changed = ImGui::Checkbox("###Argument", &port.boolValue);
                    else if (port.type == VisualScriptValueType::Vector3)
                        changed = port.name.find("色") != std::string::npos
                                      ? ImGui::ColorEdit3("###Argument", &port.vectorValue.x,
                                                          ImGuiColorEditFlags_Float |
                                                              ImGuiColorEditFlags_HDR)
                                      : ImGui::DragFloat3("###Argument", &port.vectorValue.x, .01f);
                    else
                        changed = ImGui::DragFloat(
                            "###Argument", &port.floatValue, .01f, 0,
                            port.id == "duration" ? 36000.f : 0.f, "%.6g",
                            port.id == "duration" ? ImGuiSliderFlags_AlwaysClamp : 0);
                    if (changed)
                        node.functionDefaultsOverridden = true;
                    recordActivation(before);
                    ImGui::PopID();
                }
                if (node.functionDefaultsOverridden) {
                    setPropertyCursor(offset);
                    if (ImGui::SmallButton("引数を既定値へ戻す###ResetProcessDefaults") && fn) {
                        PushUndo(graph);
                        node.functionDefaultsOverridden = false;
                        node.functionInputs = fn->inputs;
                    }
                }
            }
            break;
        }
        case VisualScriptNodeType::SetUIColor:
        case VisualScriptNodeType::SetUITextColor:
        case VisualScriptNodeType::SetUIOutline:
        case VisualScriptNodeType::SetUIShadow: {
            if (node.type == VisualScriptNodeType::SetUIShadow) {
                setPropertyCursor(0);
                const auto beforeEnabled = graph;
                ImGui::Checkbox("影###TextEffectEnabled", &node.boolValue);
                recordActivation(beforeEnabled);
                ImGui::SameLine();
                float color[4] = {node.vectorValue.x, node.vectorValue.y, node.vectorValue.z,
                                  node.floatValue};
                const auto beforeColor = graph;
                if (ImGui::ColorEdit4("色###TextEffectColor", color,
                                      ImGuiColorEditFlags_NoInputs)) {
                    node.vectorValue = {color[0], color[1], color[2]};
                    node.floatValue = color[3];
                }
                recordActivation(beforeColor);
                setPropertyCursor(28);
                const auto beforeSoftness = graph;
                ImGui::DragFloat("ぼかし###TextEffectWidth", &node.floatValueB, .1f, 0, 12);
                recordActivation(beforeSoftness);
                setPropertyCursor(56);
                const auto beforeOffset = graph;
                float offset[2] = {node.vectorValueB.x, node.vectorValueB.y};
                if (ImGui::DragFloat2("影の位置###TextShadowOffset", offset, .1f, -32, 32)) {
                    node.vectorValueB = {offset[0], offset[1], 0};
                }
                recordActivation(beforeOffset);
                break;
            }
            float row = 0;
            const bool plainColor = node.type == VisualScriptNodeType::SetUITextColor || node.type == VisualScriptNodeType::SetUIColor;
            if (!plainColor) {
                setPropertyCursor(row);
                const auto before = graph;
                ImGui::Checkbox("表示###TextEffectEnabled", &node.boolValue);
                recordActivation(before);
                row += 28;
            }
            setPropertyCursor(row);
            float color[4] = {node.vectorValue.x, node.vectorValue.y, node.vectorValue.z,
                              node.floatValue};
            const auto before = graph;
            if (ImGui::ColorEdit4("色###TextEffectColor", color)) {
                node.vectorValue = {color[0], color[1], color[2]};
                node.floatValue = color[3];
            }
            recordActivation(before);
            row += 28;
            if (!plainColor) {
                setPropertyCursor(row);
                const auto beforeWidth = graph;
                ImGui::DragFloat(node.type == VisualScriptNodeType::SetUIOutline
                                     ? "太さ###TextEffectWidth"
                                     : "ぼかし###TextEffectWidth",
                                 &node.floatValueB, .1f, 0, 12);
                recordActivation(beforeWidth);
                row += 28;
            }
            if (node.type == VisualScriptNodeType::SetUIShadow) {
                setPropertyCursor(row);
                const auto beforeOffset = graph;
                float offset[2] = {node.vectorValueB.x, node.vectorValueB.y};
                if (ImGui::DragFloat2("影の位置###TextShadowOffset", offset, .1f, -32, 32)) {
                    node.vectorValueB = {offset[0], offset[1], 0};
                }
                recordActivation(beforeOffset);
            }
            break;
        }
        case VisualScriptNodeType::SetUIFont: {
            const auto* scene = owner != nullptr ? owner->GetScene() : nullptr;
            const auto* assets = scene != nullptr ? scene->GetAssetManager() : nullptr;
            const auto path =
                assets != nullptr ? assets->GetAssetPath(node.stringValue) : std::string{};
            const auto label = node.stringValue.empty() ? std::string{"既定フォント"}
                               : path.empty()           ? node.stringValue
                                                        : path;
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            if (ImGui::BeginCombo("フォント###NodeUIFont", label.c_str())) {
                if (ImGui::Selectable("既定フォント", node.stringValue.empty())) {
                    PushUndo(graph);
                    node.stringValue.clear();
                }
                if (assets != nullptr) {
                    for (const auto& asset : assets->GetAssets(AssetType::Font)) {
                        if (ImGui::Selectable((asset.filePath + "##" + asset.guid).c_str(),
                                              node.stringValue == asset.guid)) {
                            PushUndo(graph);
                            node.stringValue = asset.guid;
                        }
                    }
                }
                ImGui::EndCombo();
            }
            setPropertyCursor(28);
            const auto beforeWeight = graph;
            int weight = static_cast<int>(node.inputCode / 100) - 1;
            const char* weights[] = {"100", "200",      "300", "標準 400", "500",
                                     "600", "太字 700", "800", "900"};
            if (ImGui::Combo("太さ###NodeUIFontWeight", &weight, weights, 9)) {
                node.inputCode = static_cast<uint32_t>((weight + 1) * 100);
            }
            recordActivation(beforeWeight);
            setPropertyCursor(56);
            const auto beforeItalic = graph;
            ImGui::Checkbox("斜体###NodeUIFontItalic", &node.boolValue);
            recordActivation(beforeItalic);
            break;
        }
        case VisualScriptNodeType::SetUIImage: {
            const auto* scene = owner != nullptr ? owner->GetScene() : nullptr;
            const auto* assets = scene != nullptr ? scene->GetAssetManager() : nullptr;
            const auto path = assets != nullptr ? assets->GetAssetPath(node.stringValue) : std::string{};
            const auto label = node.stringValue.empty() ? std::string{"画像なし"} : path.empty() ? node.stringValue : path;
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            if (ImGui::BeginCombo("###NodeUIImage", label.c_str())) {
                if (ImGui::Selectable("画像なし", node.stringValue.empty())) {
                    PushUndo(graph);
                    node.stringValue.clear();
                }
                if (assets != nullptr) {
                    for (const auto& asset : assets->GetAssets(AssetType::Texture)) {
                        if (ImGui::Selectable((asset.filePath + "##" + asset.guid).c_str(), node.stringValue == asset.guid)) {
                            PushUndo(graph);
                            node.stringValue = asset.guid;
                        }
                    }
                }
                ImGui::EndCombo();
            }
            break;
        }
        case VisualScriptNodeType::SetTimeScale:
        case VisualScriptNodeType::SetVibrationStrength: {
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph before = graph;
            if (node.type == VisualScriptNodeType::SetTimeScale) {
                ImGui::DragFloat("速さ###TimeScale", &node.floatValue, 0.01f, 0.0f, 100.0f, "%.2f");
            } else {
                ImGui::SliderFloat("強さ###VibrationStrength", &node.floatValue, 0.0f, 1.0f, "%.2f");
            }
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::HitStop: {
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph before = graph;
            float values[2] = {node.floatValue, node.floatValueB};
            if (ImGui::DragFloat2("速さ / 実時間の秒###HitStop", values, 0.01f, 0.0f, 60.0f, "%.2f")) {
                node.floatValue = values[0];
                node.floatValueB = values[1];
            }
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::PauseGame: {
            setPropertyCursor(0);
            const VisualScriptGraph before = graph;
            ImGui::Checkbox("効果音とボイスも止める###PauseSound", &node.boolValue);
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::VibratePad:
        case VisualScriptNodeType::StopVibration: {
            setPropertyCursor(0);
            playerField();
            if (node.type == VisualScriptNodeType::VibratePad) {
                setPropertyCursor(28);
                ImGui::SetNextItemWidth(propertyWidth);
                const VisualScriptGraph before = graph;
                float values[3] = {node.floatValue, node.floatValueB, node.vectorValue.x};
                if (ImGui::DragFloat3("低音 / 高音 / 秒###Vibration", values, 0.01f, 0.0f, 60.0f, "%.2f")) {
                    node.floatValue = (std::min)(values[0], 1.0f);
                    node.floatValueB = (std::min)(values[1], 1.0f);
                    node.vectorValue.x = values[2];
                }
                recordActivation(before);
            }
            break;
        }
        case VisualScriptNodeType::BeginRebind:
        case VisualScriptNodeType::ShowBinding: {
            std::array<char, 128> text{};
            std::copy_n(node.stringValue.data(), (std::min)(node.stringValue.size(), text.size() - 1), text.data());
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph beforeName = graph;
            if (ImGui::InputText("アクション###RebindAction", text.data(), text.size())) node.stringValue = text.data();
            recordActivation(beforeName);
            setPropertyCursor(28);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph beforeDevice = graph;
            int device = node.inputCode == 1 ? 1 : 0;
            const char* devices[] = {"キーボードとマウス", "パッド"};
            if (ImGui::Combo("###RebindDevice", &device, devices, 2)) {
                PushUndo(beforeDevice);
                node.inputCode = static_cast<uint32_t>(device);
            }
            setPropertyCursor(56);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph beforeSlot = graph;
            ImGui::SliderInt("何番目###RebindSlot", &node.key, 0, 7);
            recordActivation(beforeSlot);
            break;
        }
        case VisualScriptNodeType::SetUIInteractable: {
            setPropertyCursor(0);
            const VisualScriptGraph before = graph;
            ImGui::Checkbox("押せるようにする###UIInteractable", &node.boolValue);
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::SetUITextReveal: {
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph before = graph;
            ImGui::DragFloat("文字数###UITextReveal", &node.floatValue, 1, -1, 100000, "%.0f");
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::NextScene:
        case VisualScriptNodeType::RestartScene:
            setPropertyCursor(0);
            ImGui::TextWrapped("ゲーム構成の順序・現在のGUIDを使って遷移します。");
            break;
        case VisualScriptNodeType::GoToScene: {
            const auto navigation = owner != nullptr && owner->GetScene() != nullptr
                                        ? owner->GetScene()->GetGameSession()->GetSceneNavigation()
                                        : nullptr;
            std::string label = "シーンを選択";
            if (navigation != nullptr) {
                const auto found = navigation->names.find(node.stringValue);
                if (found != navigation->names.end()) {
                    label = found->second;
                }
            }
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            if (ImGui::BeginCombo("遷移先###SceneDestination", label.c_str())) {
                if (navigation != nullptr) {
                    for (const auto& guid : navigation->project.sceneOrder) {
                        const auto found = navigation->names.find(guid);
                        const auto name =
                            (found != navigation->names.end() ? found->second : guid) + "##" + guid;
                        if (ImGui::Selectable(name.c_str(), node.stringValue == guid)) {
                            PushUndo(graph);
                            node.stringValue = guid;
                        }
                    }
                }
                ImGui::EndCombo();
            }
            break;
        }
        case VisualScriptNodeType::EventButtonClick:
        case VisualScriptNodeType::SetUIText:
        case VisualScriptNodeType::ChangeScene:
        case VisualScriptNodeType::GetSharedFloat:
        case VisualScriptNodeType::SetSharedFloat:
        case VisualScriptNodeType::GetSharedBoolean:
        case VisualScriptNodeType::SetSharedBoolean:
        case VisualScriptNodeType::GetSharedVector3:
        case VisualScriptNodeType::SetSharedVector3:
        case VisualScriptNodeType::SaveGame:
        case VisualScriptNodeType::LoadGame:
        case VisualScriptNodeType::SaveExists:
        case VisualScriptNodeType::DeleteSave:
        case VisualScriptNodeType::SetLanguage:
        case VisualScriptNodeType::EventCollisionEnter:
        case VisualScriptNodeType::EventCollisionStay:
        case VisualScriptNodeType::EventCollisionExit:
        case VisualScriptNodeType::ResetBindings: {
            std::array<char, 1024> text{};
            std::copy_n(node.stringValue.data(),
                        (std::min)(node.stringValue.size(), text.size() - 1), text.data());
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph before = graph;
            if (ImGui::InputText("名前 / テキスト###GameName", text.data(), text.size())) {
                node.stringValue = text.data();
            }
            recordActivation(before);
            if (node.type == VisualScriptNodeType::ChangeScene) {
                setPropertyCursor(28);
                ImGui::SetNextItemWidth(propertyWidth);
                if (ImGui::BeginCombo("###SceneSelect", "Sceneを選択")) {
                    std::error_code ec;
                    for (std::filesystem::recursive_directory_iterator it("Resources/Scenes", ec),
                         end;
                         it != end && !ec; it.increment(ec)) {
                        if (it->path().extension() != ".json") {
                            continue;
                        }
                        const auto utf8 = it->path().generic_u8string();
                        const std::string path(reinterpret_cast<const char*>(utf8.data()),
                                               utf8.size());
                        if (ImGui::Selectable(path.c_str(), node.stringValue == path)) {
                            PushUndo(graph);
                            node.stringValue = path;
                        }
                    }
                    ImGui::EndCombo();
                }
            } else if (node.type == VisualScriptNodeType::SetUIText) {
                setPropertyCursor(28);
                ImGui::TextDisabled("{value} を数値に置換。未指定なら固定文。");
                setPropertyCursor(56);
                const VisualScriptGraph beforePrecision = graph;
                ImGui::SliderInt("小数桁###Precision", &node.key, 0, 6);
                recordActivation(beforePrecision);
                setPropertyCursor(84);
                const VisualScriptGraph beforeNumber = graph;
                ImGui::DragFloat("既定値###Number", &node.floatValue, 0.1f);
                recordActivation(beforeNumber);
            } else if (node.type == VisualScriptNodeType::SetSharedFloat) {
                setPropertyCursor(28);
                const VisualScriptGraph beforeNumber = graph;
                ImGui::DragFloat("既定値###Number", &node.floatValue, 0.1f);
                recordActivation(beforeNumber);
            } else if (node.type == VisualScriptNodeType::SetSharedBoolean) {
                setPropertyCursor(28);
                const VisualScriptGraph beforeBoolean = graph;
                ImGui::Checkbox("既定値###Boolean", &node.boolValue);
                recordActivation(beforeBoolean);
            } else if (node.type == VisualScriptNodeType::SetSharedVector3) {
                setPropertyCursor(28);
                const VisualScriptGraph beforeVector = graph;
                ImGui::DragFloat3("既定値###Vector", &node.vectorValue.x, 0.1f);
                recordActivation(beforeVector);
            }
            break;
        }
        case VisualScriptNodeType::SetUIGauge: {
            setPropertyCursor(0);
            const VisualScriptGraph before = graph;
            float values[2] = {node.floatValue, node.floatValueB};
            if (ImGui::DragFloat2("値 / 最大値###Gauge", values, 1)) {
                node.floatValue = values[0];
                node.floatValueB = values[1];
            }
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::SetUIVisible: {
            setPropertyCursor(0);
            const VisualScriptGraph before = graph;
            ImGui::Checkbox("表示###Visible", &node.boolValue);
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::SetFullscreen:
        case VisualScriptNodeType::SetVSync: {
            setPropertyCursor(0);
            const VisualScriptGraph before = graph;
            ImGui::Checkbox("有効###DisplayEnabled", &node.boolValue);
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::SetRenderScale: {
            setPropertyCursor(0);
            const VisualScriptGraph before = graph;
            ImGui::SliderFloat("倍率###RenderScale", &node.floatValue, 0.25f, 1.0f, "%.2f");
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::SetSoundPosition:
        case VisualScriptNodeType::SetSoundBus:
        case VisualScriptNodeType::SetBusVolume: {
            float y = 0;
            if (node.type != VisualScriptNodeType::SetBusVolume) {
                setPropertyCursor(y);
                ImGui::SetNextItemWidth(propertyWidth);
                const auto before = graph;
                char buffer[2048]{};
                strncpy_s(buffer, node.stringValue.c_str(), sizeof(buffer) - 1);
                if (ImGui::InputText("音声###SoundPath", buffer, sizeof(buffer)))
                    node.stringValue = buffer;
                recordActivation(before);
                y += 28;
            }
            if (node.type == VisualScriptNodeType::SetSoundPosition) {
                setPropertyCursor(y);
                ImGui::SetNextItemWidth(propertyWidth);
                const auto before = graph;
                float values[2] = {node.floatValue, node.floatValueB};
                if (ImGui::DragFloat2("最大音量まで / 聞こえなくなる距離###SoundRange", values, 0.5f, 0.01f, 100000.0f)) {
                    node.floatValue = values[0];
                    node.floatValueB = values[1];
                }
                recordActivation(before);
            } else {
                setPropertyCursor(y);
                ImGui::SetNextItemWidth(propertyWidth);
                const auto before = graph;
                const char* buses[] = {"BGM", "効果音", "ボイス"};
                ImGui::Combo("分類###SoundBus", &node.key, buses, 3);
                recordActivation(before);
                if (node.type == VisualScriptNodeType::SetBusVolume) {
                    setPropertyCursor(y + 28);
                    ImGui::SetNextItemWidth(propertyWidth);
                    const auto beforeVolume = graph;
                    ImGui::SliderFloat("音量###BusVolume", &node.floatValue, 0.0f, 1.0f, "%.2f");
                    recordActivation(beforeVolume);
                }
            }
            break;
        }
        case VisualScriptNodeType::PlayAudio:
        case VisualScriptNodeType::StopSound:
        case VisualScriptNodeType::PauseSound:
        case VisualScriptNodeType::ResumeSound:
        case VisualScriptNodeType::GetSoundState:
        case VisualScriptNodeType::SetSoundVolume:
        case VisualScriptNodeType::CrossFadeAnimation:
        case VisualScriptNodeType::BlendAnimations1D:
        case VisualScriptNodeType::SetAnimationSpeed:
        case VisualScriptNodeType::IsAnimation:
        case VisualScriptNodeType::EventAnimationTransitionFinished: {
            const auto text = [&](float y, const char* label) {
                setPropertyCursor(y);
                ImGui::SetNextItemWidth(propertyWidth);
                const auto before = graph;
                char buffer[2048]{};
                strncpy_s(buffer, node.stringValue.c_str(), sizeof(buffer) - 1);
                if (ImGui::InputText(label, buffer, sizeof(buffer)))
                    node.stringValue = buffer;
                recordActivation(before);
            };
            const auto number = [&](float y, const char* label, float& value, float min,
                                    float max) {
                setPropertyCursor(y);
                ImGui::SetNextItemWidth(propertyWidth);
                const auto before = graph;
                ImGui::DragFloat(label, &value, .01f, min, max, "%.3f",
                                 ImGuiSliderFlags_AlwaysClamp);
                recordActivation(before);
            };
            if (node.type == VisualScriptNodeType::SetAnimationSpeed) {
                number(0, "再生速度###AnimationSpeed", node.floatValue, 0, 100);
                break;
            }
            text(0, node.type == VisualScriptNodeType::BlendAnimations1D
                        ? "3クリップ（|区切り）###BlendClips"
                        : "クリップ###CrossFadeClip");
            if (node.type == VisualScriptNodeType::IsAnimation ||
                node.type == VisualScriptNodeType::EventAnimationTransitionFinished)
                break;
            if (node.type == VisualScriptNodeType::CrossFadeAnimation) {
                number(28, "ブレンド秒数###FadeSeconds", node.floatValue, 0, 60);
                number(56, "再生速度###FadeSpeed", node.floatValueB, 0, 100);
                number(84, "開始位置###FadeStart", node.vectorValue.x, 0, 1);
            } else {
                number(28, "速度パラメーター###BlendParameter", node.floatValue, -100000, 100000);
                number(56, "ブレンド秒数###BlendSeconds", node.floatValueB, 0, 60);
                setPropertyCursor(84);
                ImGui::SetNextItemWidth(propertyWidth);
                const auto before = graph;
                ImGui::DragFloat3("しきい値###BlendThresholds", &node.vectorValueB.x, .05f);
                recordActivation(before);
                number(112, "再生速度###BlendSpeed", node.vectorValue.x, 0, 100);
            }
            setPropertyCursor(140);
            const auto beforeLoop = graph;
            ImGui::Checkbox("ループ###AnimationLoop", &node.boolValue);
            recordActivation(beforeLoop);
            setPropertyCursor(168);
            bool restart = node.key != 0;
            const auto beforeRestart = graph;
            if (ImGui::Checkbox("同じ要求も再開始###AnimationRestart", &restart))
                node.key = restart ? 1 : 0;
            recordActivation(beforeRestart);
            break;
        }
        case VisualScriptNodeType::PlayAnimation:
        case VisualScriptNodeType::EventAnimationFinished:
        case VisualScriptNodeType::SetShaderMaterial:
        case VisualScriptNodeType::SetMaterialFloat: {
            std::array<char, 512> text{};
            std::copy_n(node.stringValue.data(),
                        (std::min)(node.stringValue.size(), text.size() - 1), text.data());
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph beforeText = graph;
            if (ImGui::InputText("###MediaName", text.data(), text.size())) {
                node.stringValue = text.data();
            }
            recordActivation(beforeText);
            const bool audio = node.type == VisualScriptNodeType::PlayAudio ||
                               node.type == VisualScriptNodeType::StopSound ||
                               node.type == VisualScriptNodeType::SetSoundVolume ||
                               node.type == VisualScriptNodeType::PauseSound ||
                               node.type == VisualScriptNodeType::ResumeSound ||
                               node.type == VisualScriptNodeType::GetSoundState;
            setPropertyCursor(28);
            ImGui::SetNextItemWidth(propertyWidth);
            if (audio && ImGui::BeginCombo("###WaveSelect", "音声を選択")) {
                std::error_code ec;
                for (std::filesystem::recursive_directory_iterator it("Resources", ec), end;
                     it != end && !ec; it.increment(ec)) {
                    auto extension = it->path().extension().string();
                    std::transform(
                        extension.begin(), extension.end(), extension.begin(),
                        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                    if (extension != ".wav" && extension != ".ogg" && extension != ".mp3") {
                        continue;
                    }
                    const auto utf8 = it->path().generic_u8string();
                    const std::string path(reinterpret_cast<const char*>(utf8.data()), utf8.size());
                    if (ImGui::Selectable(path.c_str(), path == node.stringValue)) {
                        PushUndo(graph);
                        node.stringValue = path;
                    }
                }
                ImGui::EndCombo();
            } else if (!audio && (node.type == VisualScriptNodeType::PlayAnimation ||
                                  node.type == VisualScriptNodeType::EventAnimationFinished)) {
                const auto* renderer =
                    component.GetOwner() != nullptr
                        ? component.GetOwner()->GetComponent<ModelRendererComponent>()
                        : nullptr;
                if (renderer != nullptr && renderer->GetModel() != nullptr &&
                    ImGui::BeginCombo("###ClipSelect", "自分のクリップから選択")) {
                    if (node.type == VisualScriptNodeType::EventAnimationFinished &&
                        ImGui::Selectable("すべてのクリップ", node.stringValue.empty())) {
                        PushUndo(graph);
                        node.stringValue.clear();
                    }
                    for (uint32_t i = 0; i < renderer->GetModel()->GetAnimationCount(); ++i) {
                        const auto* clip = renderer->GetModel()->GetAnimation(i);
                        if (clip != nullptr &&
                            ImGui::Selectable(clip->name.c_str(), node.stringValue == clip->name)) {
                            PushUndo(graph);
                            node.stringValue = clip->name;
                        }
                    }
                    ImGui::EndCombo();
                }
            } else if (node.type == VisualScriptNodeType::SetShaderMaterial) {
                auto* scene =
                    component.GetOwner() != nullptr ? component.GetOwner()->GetScene() : nullptr;
                auto* shaders = scene != nullptr ? scene->GetShaderManager() : nullptr;
                if (ImGui::BeginCombo("###ShaderSelect", "登録マテリアルから選択")) {
                    if (ImGui::Selectable("標準に戻す", node.stringValue.empty())) {
                        PushUndo(graph);
                        node.stringValue.clear();
                    }
                    if (shaders != nullptr) {
                        for (const auto& name : shaders->GetShaderNames()) {
                            if (ImGui::Selectable(name.c_str(), node.stringValue == name)) {
                                PushUndo(graph);
                                node.stringValue = name;
                            }
                        }
                    }
                    ImGui::EndCombo();
                }
            }
            if (node.type == VisualScriptNodeType::SetMaterialFloat) {
                const auto* renderer =
                    component.GetOwner() != nullptr
                        ? component.GetOwner()->GetComponent<ModelRendererComponent>()
                        : nullptr;
                const auto material =
                    renderer != nullptr ? renderer->GetShaderMaterial(node.inputCode) : nullptr;
                setPropertyCursor(28);
                ImGui::SetNextItemWidth(propertyWidth);
                if (material != nullptr &&
                    ImGui::BeginCombo("###ParameterSelect", "自分のFloatパラメーターから選択")) {
                    for (const auto& parameter : material->GetParameterDefinitions()) {
                        if (parameter.type == ShaderParameterType::Float &&
                            ImGui::Selectable(parameter.name.c_str(),
                                              node.stringValue == parameter.name)) {
                            PushUndo(graph);
                            node.stringValue = parameter.name;
                        }
                    }
                    ImGui::EndCombo();
                }
            }
            if (node.type == VisualScriptNodeType::PlayAudio ||
                node.type == VisualScriptNodeType::SetSoundVolume ||
                node.type == VisualScriptNodeType::PlayAnimation ||
                node.type == VisualScriptNodeType::SetMaterialFloat) {
                setPropertyCursor(56);
                ImGui::SetNextItemWidth(propertyWidth);
                const VisualScriptGraph beforeValue = graph;
                ImGui::DragFloat(node.type == VisualScriptNodeType::PlayAnimation
                                     ? "再生速度###Value"
                                 : audio ? "音量 (0-1)###Value"
                                         : "値###Value",
                                 &node.floatValue, 0.01f);
                recordActivation(beforeValue);
            }
            if (node.type == VisualScriptNodeType::PlayAudio ||
                node.type == VisualScriptNodeType::PlayAnimation) {
                setPropertyCursor(84);
                const VisualScriptGraph beforeLoop = graph;
                ImGui::Checkbox("ループ###Loop", &node.boolValue);
                recordActivation(beforeLoop);
            }
            if (node.type == VisualScriptNodeType::PlayAnimation) {
                setPropertyCursor(110);
                bool restart = node.key != 0;
                const VisualScriptGraph beforeRestart = graph;
                if (ImGui::Checkbox("同じクリップも最初から###Restart", &restart)) {
                    node.key = restart ? 1 : 0;
                }
                recordActivation(beforeRestart);
            }
            if (node.type == VisualScriptNodeType::EventAnimationFinished) {
                setPropertyCursor(56);
                ImGui::TextDisabled("クリップ名が空なら全終了を受信");
            }
            if (node.type == VisualScriptNodeType::SetShaderMaterial ||
                node.type == VisualScriptNodeType::SetMaterialFloat) {
                setPropertyCursor(84);
                ImGui::SetNextItemWidth(propertyWidth);
                const VisualScriptGraph beforeSlot = graph;
                ImGui::InputScalar("Material Slot###Slot", ImGuiDataType_U32, &node.inputCode);
                recordActivation(beforeSlot);
            }
            break;
        }
        case VisualScriptNodeType::SetRendererColor: {
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            float color[4] = {node.vectorValue.x, node.vectorValue.y, node.vectorValue.z,
                              node.floatValue};
            const VisualScriptGraph beforeColor = graph;
            if (ImGui::ColorEdit4("###RendererColor", color)) {
                node.vectorValue = {color[0], color[1], color[2]};
                node.floatValue = color[3];
            }
            recordActivation(beforeColor);
            break;
        }
        case VisualScriptNodeType::StopParticles: {
            setPropertyCursor(0);
            const VisualScriptGraph beforeClear = graph;
            ImGui::Checkbox("既存粒子も消す###ClearParticles", &node.boolValue);
            recordActivation(beforeClear);
            break;
        }
        case VisualScriptNodeType::CompareTag: {
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            std::array<char,128> text{};
            std::copy_n(node.stringValue.data(), (std::min)(node.stringValue.size(), text.size()-1), text.data());
            const auto before = graph;
            if (ImGui::InputText("タグ###Name", text.data(), text.size())) node.stringValue = text.data();
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::MoveAction: {
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            std::array<char,128> text{};
            std::copy_n(node.stringValue.data(), (std::min)(node.stringValue.size(), text.size()-1), text.data());
            const auto before = graph;
            if (ImGui::InputText("アクション名###Name", text.data(), text.size())) node.stringValue = text.data();
            recordActivation(before);
            setPropertyCursor(30);
            ImGui::TextDisabled("名前+X / 名前+Y → XZ移動");
            setPropertyCursor(58);
            playerField();
            break;
        }
        case VisualScriptNodeType::ActionValue:
        case VisualScriptNodeType::ActionPressed:
        case VisualScriptNodeType::ActionTriggered:
        case VisualScriptNodeType::ActionReleased: {
            // File-only documents have no live controller. Read the same project configuration
            // once per modification, so the asset editor can still show inherited bindings.
            static InputManager fallback;
            static std::filesystem::file_time_type configTime{};
            std::error_code ec;
            const auto time = std::filesystem::last_write_time("Resources/InputActions.cfg", ec);
            if (!ec && time != configTime) { std::string error; fallback.LoadActionBindings("Resources/InputActions.cfg", error); configTime = time; }
            auto* input = component.GetInputManager();
            if (!input) input = &fallback;
            const auto& actions = input->GetActionBindings();
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth - playerFieldWidth - 4);
            if (ImGui::BeginCombo("###ActionList", node.stringValue.c_str())) {
                for (const auto& [name, bindings] : actions) {
                    (void)bindings;
                    if (ImGui::Selectable(name.c_str(), name == node.stringValue)) {
                        PushUndo(graph); node.stringValue = name; node.actionBindings.reset();
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine(0, 4);
            playerField();
            if (editMode_ == EditMode::Detailed) {
                setPropertyCursor(28);
                std::array<char,128> text{};
                std::copy_n(node.stringValue.data(), (std::min)(node.stringValue.size(), text.size()-1), text.data());
                ImGui::SetNextItemWidth(propertyWidth);
                const auto before = graph;
                if (ImGui::InputText("###CustomAction", text.data(), text.size())) { node.stringValue = text.data(); node.actionBindings.reset(); }
                recordActivation(before);
            }
            const auto found = actions.find(node.stringValue);
            auto bindings = node.actionBindings ? *node.actionBindings :
                found != actions.end() ? found->second : std::vector<InputActionBinding>{};
            bool changed = false, reset = false, numericEdit = false, numericActivated = false;
            setPropertyCursor(56);
            ImGui::TextDisabled(node.actionBindings ? "グラフで個別設定" : "プロジェクト設定を使用");
            const auto label = [&](const InputActionBinding& binding) -> std::string {
                using S = InputActionSource;
                if (binding.source == S::Key) return "キー: " + GetKeyName(binding.code);
                if (binding.source == S::MouseButton) {
                    const char* names[] = {"左", "右", "中央", "X1", "X2"};
                    return std::string("マウス: ") + (binding.code >= 0 && binding.code < 5 ? names[binding.code] : "?");
                }
                if (binding.source == S::GamepadButton) {
                    constexpr int codes[] = {0x1000,0x2000,0x4000,0x8000,0x100,0x200,0x10,0x20,0x40,0x80,1,2,4,8};
                    const char* names[] = {"A","B","X","Y","LB","RB","Start","Back","L3","R3","上","下","左","右"};
                    for (int i=0;i<14;++i) if(binding.code==codes[i]) return std::string("パッド: ")+names[i];
                    return "パッド: 複数ボタン";
                }
                const char* names[] = {"左スティックX","左スティックY","右スティックX","右スティックY","左トリガー","右トリガー","マウス移動X","マウス移動Y","ホイール"};
                const int index = static_cast<int>(binding.source)-3;
                return index >= 0 && index < 9 ? names[index] : "?";
            };
            int remove = -1;
            for (int i=0;i<static_cast<int>(bindings.size());++i) {
                auto& binding = bindings[i];
                ImGui::PushID(i);
                setPropertyCursor(84.f + 56.f*i);
                ImGui::SetNextItemWidth(propertyWidth-28*zoom);
                if (ImGui::BeginCombo("###BindingChoice", label(binding).c_str())) {
                    const auto choice = [&](InputActionSource source, int code) {
                        const InputActionBinding value{source,code,binding.scale};
                        if (ImGui::Selectable(label(value).c_str(), binding.source==source && binding.code==code)) {
                            binding=value; changed=true;
                        }
                    };
                    if (ImGui::BeginTabBar("InputDevices")) {
                        if (ImGui::BeginTabItem("キー")) {
                            int category=-1;
                            for (const auto& key : GetKeyChoices()) {
                                if (key.category != category) { ImGui::Separator(); category=key.category; }
                                choice(InputActionSource::Key,key.code);
                            }
                            ImGui::EndTabItem();
                        }
                        if (ImGui::BeginTabItem("マウス")) { for(int code=0;code<5;++code)choice(InputActionSource::MouseButton,code); ImGui::EndTabItem(); }
                        if (ImGui::BeginTabItem("パッド")) {
                            for(int code:{0x1000,0x2000,0x4000,0x8000,0x100,0x200,0x10,0x20,0x40,0x80,1,2,4,8})choice(InputActionSource::GamepadButton,code);
                            for(int source=3;source<=8;++source)choice(static_cast<InputActionSource>(source),0);
                            ImGui::EndTabItem();
                        }
                        if (ImGui::BeginTabItem("軸")) { for(int source=3;source<=11;++source)choice(static_cast<InputActionSource>(source),0); ImGui::EndTabItem(); }
                        ImGui::EndTabBar();
                    }
                    ImGui::EndCombo();
                }
                ImGui::SameLine(); if(ImGui::SmallButton("×"))remove=i;
                setPropertyCursor(112.f+56.f*i);
                ImGui::SetNextItemWidth(propertyWidth);
                if (ImGui::DragFloat("倍率###BindingScale", &binding.scale,.1f,-100,100,"%.2f",ImGuiSliderFlags_AlwaysClamp)) { changed = true; numericEdit = true; }
                if (ImGui::IsItemActivated()) numericActivated = true;
                if(ImGui::IsItemHovered())ImGui::SetTooltip("移動の左・下は -1、右・上は +1。ゲームパッド入力も併用できます。");
                ImGui::PopID();
            }
            if(remove>=0){bindings.erase(bindings.begin()+remove);changed=true;}
            setPropertyCursor(84.f+56.f*static_cast<float>(bindings.size()));
            ImGui::BeginDisabled(bindings.size()>=8);
            if(ImGui::SmallButton("＋割り当て")){bindings.push_back({InputActionSource::Key,VK_SPACE,1});changed=true;}
            ImGui::EndDisabled();
            ImGui::SameLine(); reset=ImGui::SmallButton("設定を戻す");
            if (numericActivated && !changed && !reset) PushUndo(graph);
            if(changed || reset) {
                const auto before=graph;
                std::string error;
                if(graph.SetActionBindings(node.id,reset?InputBindingOverride{}:InputBindingOverride{bindings},error)) {
                    if (!numericEdit || numericActivated) PushUndo(before);
                    status_="同じグラフの「"+node.stringValue+"」のキー・ボタンを変更しました。保存すると保持されます。";
                } else status_=error;
            }
            break;
        }
        case VisualScriptNodeType::MousePressed:
        case VisualScriptNodeType::MouseTriggered:
        case VisualScriptNodeType::MouseReleased: {
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            const char* names[] = {"Left", "Right", "Middle", "X1", "X2"};
            int code = static_cast<int>(node.inputCode);
            const VisualScriptGraph before = graph;
            if (ImGui::Combo("###MouseButton", &code, names, 5)) {
                PushUndo(before);
                node.inputCode = static_cast<uint32_t>(code);
            }
            break;
        }
        case VisualScriptNodeType::GamepadPressed:
        case VisualScriptNodeType::GamepadTriggered:
        case VisualScriptNodeType::GamepadReleased: {
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            constexpr uint32_t codes[] = {0x1000, 0x2000, 0x4000, 0x8000, 0x100, 0x200, 0x10,
                                          0x20,   0x40,   0x80,   1,      2,     4,     8};
            constexpr const char* names[] = {"A",          "B",          "X",        "Y",
                                             "LB",         "RB",         "Start",    "Back",
                                             "L Stick",    "R Stick",    "D-pad Up", "D-pad Down",
                                             "D-pad Left", "D-pad Right"};
            int selected = 0;
            for (int i = 0; i < 14; ++i) {
                if (codes[i] == node.inputCode) {
                    selected = i;
                }
            }
            const VisualScriptGraph before = graph;
            ImGui::SetNextItemWidth(propertyWidth - playerFieldWidth - 4);
            if (ImGui::Combo("###PadButton", &selected, names, 14)) {
                PushUndo(before);
                node.inputCode = codes[selected];
            }
            ImGui::SameLine(0, 4);
            playerField();
            break;
        }
        case VisualScriptNodeType::GamepadConnected:
        case VisualScriptNodeType::GamepadLeftStick:
        case VisualScriptNodeType::GamepadRightStick:
        case VisualScriptNodeType::GamepadLeftTrigger:
        case VisualScriptNodeType::GamepadRightTrigger: {
            setPropertyCursor(0);
            playerField();
            break;
        }
        case VisualScriptNodeType::CapsuleCast:
        case VisualScriptNodeType::Raycast:
        case VisualScriptNodeType::LayerMatches: {
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            const char* preview = node.layerMask == 0xFFFFFFFFu ? "すべて"
                                  : node.layerMask == 0         ? "なし"
                                                                : "選択したレイヤー";
            if (ImGui::BeginCombo("対象レイヤー###Mask", preview)) {
                if (ImGui::SmallButton("すべて")) {
                    PushUndo(graph);
                    node.layerMask = 0xFFFFFFFFu;
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("なし")) {
                    PushUndo(graph);
                    node.layerMask = 0;
                }
                for (uint32_t layer = 0; layer < 32; ++layer) {
                    bool selected = (node.layerMask & (1u << layer)) != 0;
                    const std::string label = "Layer " + std::to_string(layer);
                    if (ImGui::Checkbox(label.c_str(), &selected)) {
                        PushUndo(graph);
                        if (selected) {
                            node.layerMask |= 1u << layer;
                        } else {
                            node.layerMask &= ~(1u << layer);
                        }
                    }
                }
                ImGui::EndCombo();
            }
            if (node.type == VisualScriptNodeType::Raycast ||
                node.type == VisualScriptNodeType::CapsuleCast) {
                setPropertyCursor(28);
                ImGui::SetNextItemWidth(propertyWidth);
                const VisualScriptGraph beforeDirection = graph;
                ImGui::DragFloat3("方向###RayDirection", &node.vectorValueB.x, 0.05f);
                recordActivation(beforeDirection);
                setPropertyCursor(56);
                ImGui::SetNextItemWidth(propertyWidth);
                const VisualScriptGraph beforeDistance = graph;
                ImGui::DragFloat("距離###RayDistance", &node.floatValue, 0.1f, 0, 100000);
                recordActivation(beforeDistance);
                setPropertyCursor(84);
                const VisualScriptGraph beforeTriggers = graph;
                ImGui::Checkbox("Triggerも含む###RayTriggers", &node.boolValue);
                recordActivation(beforeTriggers);
                if (node.type == VisualScriptNodeType::CapsuleCast) {
                    setPropertyCursor(112);
                    ImGui::SetNextItemWidth(propertyWidth);
                    const auto beforeRadius = graph;
                    ImGui::DragFloat("半径###CastRadius", &node.floatValueB, .01f, .001f, 1000);
                    recordActivation(beforeRadius);
                    setPropertyCursor(140);
                    ImGui::SetNextItemWidth(propertyWidth);
                    const auto beforeHeight = graph;
                    ImGui::DragFloat("全高###CastHeight", &node.vectorValue.x, .01f,
                                     2 * node.floatValueB, 2000);
                    recordActivation(beforeHeight);
                }
            }
            break;
        }
        case VisualScriptNodeType::ClampFloat: {
            setPropertyCursor(0.0f);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph before = graph;
            float values[3] = {node.floatValue, node.floatValueB, node.vectorValue.x};
            if (ImGui::DragFloat3("値 / 最小 / 最大###Clamp", values, 0.05f)) {
                node.floatValue = values[0];
                node.floatValueB = values[1];
                node.vectorValue.x = values[2];
            }
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::AddVector3:
        case VisualScriptNodeType::SubtractVector3:
        case VisualScriptNodeType::VectorDistance:
        case VisualScriptNodeType::NormalizeVector3:
        case VisualScriptNodeType::ScaleVector3: {
            setPropertyCursor(0.0f);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph before = graph;
            ImGui::DragFloat3("A###VectorA", &node.vectorValue.x, 0.05f);
            recordActivation(before);
            setPropertyCursor(30.0f);
            if (node.type == VisualScriptNodeType::ScaleVector3) {
                const VisualScriptGraph beforeScale = graph;
                ImGui::SetNextItemWidth(propertyWidth);
                ImGui::DragFloat("係数###Factor", &node.floatValue, 0.05f);
                recordActivation(beforeScale);
            } else if (node.type != VisualScriptNodeType::NormalizeVector3) {
                ImGui::TextDisabled("Bの既定値は0。ピン接続で指定。");
            }
            break;
        }
        case VisualScriptNodeType::Delay:
        case VisualScriptNodeType::StartTimer:
        case VisualScriptNodeType::StopTimer:
        case VisualScriptNodeType::EventCustom:
        case VisualScriptNodeType::SendCustomEvent:
        case VisualScriptNodeType::Cooldown: {
            const bool named = node.type == VisualScriptNodeType::StartTimer ||
                               node.type == VisualScriptNodeType::StopTimer ||
                               node.type == VisualScriptNodeType::EventCustom ||
                               node.type == VisualScriptNodeType::SendCustomEvent;
            if (named) {
                std::array<char, 128> text{};
                std::copy_n(node.stringValue.data(),
                            (std::min)(node.stringValue.size(), text.size() - 1), text.data());
                setPropertyCursor(0.0f);
                ImGui::SetNextItemWidth(propertyWidth);
                const VisualScriptGraph before = graph;
                if (ImGui::InputText("名前###EventOrTimerName", text.data(), text.size())) {
                    node.stringValue = text.data();
                }
                recordActivation(before);
            }
            if (node.type != VisualScriptNodeType::StopTimer &&
                node.type != VisualScriptNodeType::EventCustom) {
                setPropertyCursor(named ? 30.0f : 0.0f);
                ImGui::SetNextItemWidth(propertyWidth);
                const VisualScriptGraph before = graph;
                ImGui::DragFloat(node.type == VisualScriptNodeType::SendCustomEvent
                                     ? "値###EventValue"
                                     : "秒数###Duration",
                                 &node.floatValue, 0.05f);
                recordActivation(before);
            }
            if (node.type == VisualScriptNodeType::StartTimer) {
                setPropertyCursor(60.0f);
                const VisualScriptGraph before = graph;
                ImGui::Checkbox("繰り返す###Repeat", &node.boolValue);
                recordActivation(before);
            }
            break;
        }
        case VisualScriptNodeType::DoOnce:
            setPropertyCursor(0.0f);
            ImGui::TextDisabled("リセット実行で再び通過できます。");
            break;
        case VisualScriptNodeType::KeyPressed:
        case VisualScriptNodeType::KeyTriggered: {
            setPropertyCursor(0.0f);
            ImGui::Text("キー: %s", GetKeyName(node.key).c_str());
            setPropertyCursor(24.0f);
            if (ImGui::Button("キーを選択###ChooseVisualScriptKey", ImVec2(propertyWidth, 0.0f))) {
                keyPickerNodeId_ = node.id;
                openKeyPickerRequested_ = true;
            }
            break;
        }
        case VisualScriptNodeType::SpawnExplosion: {
            setPropertyCursor(0.0f);
            ImGui::TextUnformatted("大きさ（1で標準、未接続時）");
            setPropertyCursor(22.0f);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph before = graph;
            ImGui::DragFloat("###ExplosionScale", &node.floatValue, 0.05f, 0.1f, 5.0f);
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::FloatValue:
        case VisualScriptNodeType::PrintFloat: {
            setPropertyCursor(0.0f);
            ImGui::TextUnformatted("既定値");
            setPropertyCursor(22.0f);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph before = graph;
            ImGui::DragFloat("###FloatValue", &node.floatValue, 0.05f);
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::ColorBrightness: {
            setPropertyCursor(0);
            ImGui::SetNextItemWidth(propertyWidth);
            const auto before = graph;
            ImGui::ColorEdit3("色###BrightnessColor", &node.vectorValue.x,
                              ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::Vector3Value:
        case VisualScriptNodeType::MakeVector3:
        case VisualScriptNodeType::SetPosition:
        case VisualScriptNodeType::SetRotation:
        case VisualScriptNodeType::SetScale:
        case VisualScriptNodeType::SetVelocity:
        case VisualScriptNodeType::AddForce:
        case VisualScriptNodeType::AddImpulse: {
            setPropertyCursor(0.0f);
            ImGui::TextUnformatted("既定値");
            setPropertyCursor(22.0f);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph before = graph;
            ImGui::DragFloat3("###VectorValue", &node.vectorValue.x, 0.05f);
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::Translate:
        case VisualScriptNodeType::RotateGameObject:
        case VisualScriptNodeType::ScaleGameObject:
        case VisualScriptNodeType::TranslateGameObject: {
            setPropertyCursor(0.0f);
            ImGui::TextUnformatted("加算量 (回転はrad)");
            setPropertyCursor(22.0f);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph beforeMovement = graph;
            ImGui::DragFloat3("###Movement", &node.vectorValue.x, 0.05f);
            recordActivation(beforeMovement);
            setPropertyCursor(50.0f);
            const VisualScriptGraph beforePerSecond = graph;
            ImGui::Checkbox("毎秒の加算量###PerSecond", &node.boolValue);
            recordActivation(beforePerSecond);
            break;
        }
        case VisualScriptNodeType::BooleanAnd: {
            setPropertyCursor(0.0f);
            const VisualScriptGraph before = graph;
            ImGui::Checkbox("未接続時の値###BoolValue", &node.boolValue);
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::EqualFloat:
        case VisualScriptNodeType::LessFloat:
        case VisualScriptNodeType::GreaterFloat:
        case VisualScriptNodeType::AddFloat:
        case VisualScriptNodeType::SubtractFloat:
        case VisualScriptNodeType::DivideFloat:
        case VisualScriptNodeType::RandomFloat:
        case VisualScriptNodeType::RandomInteger:
        case VisualScriptNodeType::MultiplyFloat: {
            setPropertyCursor(0.0f);
            ImGui::TextUnformatted("未接続時の A / B");
            setPropertyCursor(22.0f);
            ImGui::SetNextItemWidth(propertyWidth);
            float values[2] = {node.floatValue, node.floatValueB};
            const VisualScriptGraph before = graph;
            if (ImGui::DragFloat2("###FloatDefaults", values, 0.05f)) {
                node.floatValue = values[0];
                node.floatValueB = values[1];
            }
            recordActivation(before);
            break;
        }
        case VisualScriptNodeType::GetBooleanVariable:
        case VisualScriptNodeType::SetBooleanVariable:
            drawVariableSelector(VisualScriptValueType::Boolean);
            break;
        case VisualScriptNodeType::GetFloatVariable:
        case VisualScriptNodeType::SetFloatVariable:
            drawVariableSelector(VisualScriptValueType::Float);
            break;
        case VisualScriptNodeType::GetGameObjectVariable:
        case VisualScriptNodeType::SetGameObjectVariable:
            drawVariableSelector(VisualScriptValueType::GameObject);
            break;
        case VisualScriptNodeType::GetVector3Variable:
        case VisualScriptNodeType::SetVector3Variable:
            drawVariableSelector(VisualScriptValueType::Vector3);
            break;
        case VisualScriptNodeType::SpawnPrefab:
        case VisualScriptNodeType::FindGameObject: {
            setPropertyCursor(0.0f);
            ImGui::TextUnformatted(node.type == VisualScriptNodeType::SpawnPrefab ? "Prefab GUID"
                                                                                  : "検索する名前");
            std::array<char, 128> name{};
            std::copy_n(node.stringValue.data(),
                        (std::min)(node.stringValue.size(), name.size() - 1), name.data());
            setPropertyCursor(22.0f);
            ImGui::SetNextItemWidth(propertyWidth);
            const VisualScriptGraph before = graph;
            if (ImGui::InputText("###GameObjectName", name.data(), name.size())) {
                node.stringValue = name.data();
            }
            recordActivation(before);
            if (node.type == VisualScriptNodeType::SpawnPrefab) {
                setPropertyCursor(50.0f);
                ImGui::SetNextItemWidth(propertyWidth);
                const VisualScriptGraph beforePosition = graph;
                ImGui::DragFloat3("位置###SpawnPosition", &node.vectorValue.x, 0.05f);
                recordActivation(beforePosition);
            }
            break;
        }
        case VisualScriptNodeType::SetGameObjectActive: {
            setPropertyCursor(0.0f);
            const VisualScriptGraph before = graph;
            ImGui::Checkbox("未接続時は有効###ActiveValue", &node.boolValue);
            recordActivation(before);
            break;
        }
        default:
            setPropertyCursor(0.0f);
            ImGui::TextDisabled("設定項目なし");
            break;
        }
    ImGui::EndDisabled();
    ImGui::PopID();
#else
    (void)component;
    (void)node;
    (void)originX;
    (void)originY;
#endif
}

void VisualScriptEditor::DrawInputSelector(
    VisualScriptGraph& graph,
    const VisualScriptNode& targetNode,
    int inputPinIndex) {
#ifdef USE_IMGUI
    const auto& inputPins = VisualScriptGraph::GetInputPins(targetNode);
    if (inputPinIndex < 0 ||
        inputPinIndex >= static_cast<int>(inputPins.size())) {
        return;
    }
    const VisualScriptLink* current =
        graph.FindInputLink(targetNode.id, inputPinIndex);
    std::string preview = inputPins[inputPinIndex].name;
    if (current != nullptr) {
        if (const VisualScriptNode* source = graph.FindNode(current->sourceNodeId)) {
            const auto& outputs = VisualScriptGraph::GetOutputPins(*source);
            if (current->sourcePinIndex >= 0 &&
                current->sourcePinIndex < static_cast<int>(outputs.size())) {
                preview += " ← " + source->name + "." +
                    outputs[current->sourcePinIndex].name;
            }
        }
    } else {
        preview += " (未接続)";
    }

    ImGui::PushID(inputPinIndex);
    if (ImGui::BeginCombo("###InputSource", preview.c_str())) {
        if (ImGui::Selectable("未接続", current == nullptr)) {
            if (current != nullptr) {
                PushUndo(graph);
            }
            graph.DisconnectInput(targetNode.id, inputPinIndex);
        }
        for (const VisualScriptNode& source : graph.GetNodes()) {
            if (source.id == targetNode.id) {
                continue;
            }
            const auto& outputs = VisualScriptGraph::GetOutputPins(source);
            for (int outputIndex = 0;
                outputIndex < static_cast<int>(outputs.size());
                ++outputIndex) {
                const auto check = graph.CanConnect({source.id,outputIndex,VisualScriptGraph::PinDirection::Output,{}},
                    {targetNode.id,inputPinIndex,VisualScriptGraph::PinDirection::Input,{}});
                if (!check.allowed) { continue; }
                const std::string label = source.name + " / " + outputs[outputIndex].name +
                    (check.ReplacesExisting() ? "（既存の接続を置換）" : "") + "###" +
                    std::to_string(source.id) + ":" +
                    std::to_string(outputIndex);
                const bool selected = current != nullptr &&
                    current->sourceNodeId == source.id &&
                    current->sourcePinIndex == outputIndex;
                if (ImGui::Selectable(label.c_str(), selected) && !check.alreadyConnected) {
                    std::string error;
                    const VisualScriptGraph before = graph;
                    if (!graph.Connect(
                        source.id, outputIndex, targetNode.id,
                        inputPinIndex, &error)) {
                        status_ = error;
                    } else {
                        PushUndo(before);
                        status_ = "ノードを接続しました。";
                    }
                }
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
#else
    (void)graph;
    (void)targetNode;
    (void)inputPinIndex;
#endif
}

void VisualScriptEditor::RefreshTraceHighlights(const VisualScriptComponent& component) {
    nodeTraceHighlights_.clear();
    linkTraceHighlights_.clear();
    constexpr double lifetime = 0.35;
    double now = VisualScriptRuntime::GetTraceTimeSeconds();
    const auto* owner = component.GetOwner();
    const auto session = owner != nullptr && owner->GetScene() != nullptr ? owner->GetScene()->GetGameSession() : nullptr;
    // Keep the most recent path visible for as long as the simulation is paused.
    if (session != nullptr && session->IsPaused() && !component.GetExecutionTrace().empty()) {
        now = component.GetExecutionTrace().back().timestamp;
    }
    for (const auto& entry : component.GetExecutionTrace()) {
        if(entry.graphId!=activeGraphId_)continue;
        const double age = now - entry.timestamp;
        if (age < 0.0 || age >= lifetime) { continue; }
        const float strength = static_cast<float>(1.0 - age / lifetime);
        if (entry.kind == VisualScriptRuntime::TraceKind::Node || entry.kind == VisualScriptRuntime::TraceKind::TimerResume) {
            if(entry.graphId!=activeGraphId_)continue;
            const auto* node = ActiveGraph(component.GetGraph()).FindNode(entry.nodeId);
            if (node != nullptr && node->type == entry.nodeType) {
                nodeTraceHighlights_[entry.nodeId] = (std::max)(nodeTraceHighlights_[entry.nodeId], strength);
            }
        } else if (entry.kind == VisualScriptRuntime::TraceKind::Link) {
            linkTraceHighlights_[entry.linkId] = (std::max)(linkTraceHighlights_[entry.linkId], strength);
        }
    }
}

void VisualScriptEditor::DrawExecutionTrace(VisualScriptComponent& component) {
#ifdef USE_IMGUI
    if (!ImGui::CollapsingHeader("実行履歴###VisualScriptExecutionTrace")) { return; }
    bool enabled = component.IsTraceEnabled();
    if (ImGui::Checkbox("実行を記録###RecordVisualScript", &enabled)) { component.SetTraceEnabled(enabled); }
    ImGui::SameLine();
    if (ImGui::SmallButton("履歴を消去###ClearVisualScriptTrace")) { component.ClearExecutionTrace(); }
    ImGui::SameLine();
    const auto& trace = component.GetExecutionTrace();
    ImGui::TextDisabled("%d / %d 件", static_cast<int>(trace.size()), static_cast<int>(VisualScriptRuntime::kMaximumTraceEntries));
    if (component.GetDroppedTraceEntries() != 0) {
        ImGui::TextDisabled("古い %llu 件を省略しています。", static_cast<unsigned long long>(component.GetDroppedTraceEntries()));
    }
    ImGui::BeginChild("VisualScriptTraceList", ImVec2(0, 160), true, ImGuiWindowFlags_HorizontalScrollbar);
    if (trace.empty()) { ImGui::TextDisabled("再生中のイベントと処理経路を表示します。"); }
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(trace.size()));
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const auto& entry = trace[trace.size() - 1 - static_cast<size_t>(row)];
            std::string text = "#" + std::to_string(entry.sequence) + " / 呼出#" + std::to_string(entry.invocationId) + " ";
            int selectId = entry.nodeId;
            switch (entry.kind) {
            case VisualScriptRuntime::TraceKind::Event:
                text += "[イベント] ";
                text += VisualScriptGraph::GetNodeDisplayName(entry.nodeType);
                break;
            case VisualScriptRuntime::TraceKind::TimerResume:
                text += "[再開] ";
                text += VisualScriptGraph::GetNodeDisplayName(entry.nodeType);
                text += " (元の呼出#" + std::to_string(entry.originInvocationId) + ")";
                break;
            case VisualScriptRuntime::TraceKind::Link:
                text += "[接続#" + std::to_string(entry.linkId) + "] #" + std::to_string(entry.sourceNodeId) + " → #" + std::to_string(entry.targetNodeId);
                selectId = entry.targetNodeId;
                break;
            case VisualScriptRuntime::TraceKind::Node:
                text += entry.valueEvaluation ? "[値計算] " : "[ノード] ";
                text += "#" + std::to_string(entry.nodeId) + " ";
                text += VisualScriptGraph::GetNodeDisplayName(entry.nodeType);
                break;
            }
            if(entry.graphId!="main")text="[関数 "+entry.graphId+" / 呼出 "+std::to_string(entry.callId)+"] "+text;
            if (!entry.eventName.empty()) { text += " : " + entry.eventName; }
            if (entry.otherObjectId != 0) { text += " / 相手#" + std::to_string(entry.otherObjectId); }
            ImGui::PushID(static_cast<int>(entry.sequence));
            if (ImGui::Selectable(text.c_str(), IsNodeSelected(selectId)) && component.GetGraph().FindGraph(entry.graphId)!=nullptr && component.GetGraph().FindGraph(entry.graphId)->FindNode(selectId)!=nullptr) {
                NavigateGraph(entry.graphId,selectId);
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
#else
    (void)component;
#endif
}

void VisualScriptEditor::DrawPinValueTooltip(const VisualScriptComponent& component) {
#ifdef USE_IMGUI
    const auto* node = ActiveGraph(component.GetGraph()).FindNode(hoveredValueNodeId_);
    if (node == nullptr) { return; }
    const auto& pins = hoveredValuePinIsOutput_ ? VisualScriptGraph::GetOutputPins(*node) : VisualScriptGraph::GetInputPins(*node);
    if (hoveredValuePinIndex_ < 0 || hoveredValuePinIndex_ >= static_cast<int>(pins.size())) { return; }
    const auto direction = hoveredValuePinIsOutput_ ? VisualScriptRuntime::PinDirection::Output : VisualScriptRuntime::PinDirection::Input;
    ImGui::BeginTooltip();
    ImGui::Text("%s / %s", node->name.c_str(), pins[hoveredValuePinIndex_].name);
    if (pins[hoveredValuePinIndex_].type == VisualScriptValueType::Execution) {
        ImGui::TextDisabled("処理の実行順を表すピンです。");
    } else if (const auto* snapshot = CurrentPinSnapshot(component, *node, direction, hoveredValuePinIndex_,ActiveGraph(component.GetGraph()))) {
        if (snapshot->hasValue) { ImGui::Text("値: %s", FormatDebugValue(snapshot->value, component).c_str()); }
        else { ImGui::TextColored(ImVec4(1,0.45f,0.35f,1), "%s", snapshot->error.empty() ? "評価に失敗しました。" : snapshot->error.c_str()); }
        if (snapshot->usedDefault) { ImGui::TextDisabled("未接続時の設定値を使用"); }
        ImGui::TextDisabled("最後の記録: %.2f 秒前 / 呼出#%llu",
            (std::max)(0.0, VisualScriptRuntime::GetTraceTimeSeconds() - snapshot->timestamp),
            static_cast<unsigned long long>(snapshot->invocationId));
    } else { ImGui::TextDisabled("未評価 / 記録なし"); }
    ImGui::EndTooltip();
#else
    (void)component;
#endif
}

void VisualScriptEditor::DrawRuntimeValues(VisualScriptComponent& component) {
#ifdef USE_IMGUI
    if (!ImGui::CollapsingHeader("実行時の値###VisualScriptRuntimeValues")) { return; }
    ImGui::TextDisabled("ピンは最後に記録した値、変数は現在値です。");
    bool enabled = component.IsTraceEnabled();
    if (ImGui::Checkbox("ピンの値・実行履歴を記録###RecordVisualScriptValues", &enabled)) { component.SetTraceEnabled(enabled); }
    if (!ImGui::BeginTabBar("RuntimeValueTabs")) { return; }
    if (ImGui::BeginTabItem("ピンの値")) {
        ImGui::TextDisabled("選択ノードを表示します。未選択なら全体が対象です。");
        ImGui::BeginChild("VisualScriptPinValues", ImVec2(0,160), true);
        if (ImGui::BeginTable("PinValuesTable", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("ノード"); ImGui::TableSetupColumn("ピン");
            ImGui::TableSetupColumn("値"); ImGui::TableSetupColumn("最後の記録"); ImGui::TableHeadersRow();
            const double now = VisualScriptRuntime::GetTraceTimeSeconds();
            for (const auto& [address, recorded] : component.GetPinValues()) {
                (void)recorded;
                if(address.graphId!=activeGraphId_)continue;
                const auto* node = ActiveGraph(component.GetGraph()).FindNode(address.nodeId);
                if (node == nullptr || (!selectedNodeIds_.empty() && !IsNodeSelected(node->id))) { continue; }
                const auto* snapshot = CurrentPinSnapshot(component, *node, address.direction, address.pinIndex,ActiveGraph(component.GetGraph()),address.callId);
                if (snapshot == nullptr) { continue; }
                const bool output = address.direction == VisualScriptRuntime::PinDirection::Output;
                const auto& pins = output ? VisualScriptGraph::GetOutputPins(*node) : VisualScriptGraph::GetInputPins(*node);
                if (address.pinIndex < 0 || address.pinIndex >= static_cast<int>(pins.size())) { continue; }
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0); ImGui::Text("%s / 呼出#%llu",node->name.c_str(),static_cast<unsigned long long>(address.callId));
                ImGui::TableSetColumnIndex(1); ImGui::Text("%s: %s", output ? "出力" : "入力", pins[address.pinIndex].name);
                ImGui::TableSetColumnIndex(2);
                if (snapshot->hasValue) { ImGui::TextUnformatted(FormatDebugValue(snapshot->value, component).c_str()); }
                else { ImGui::TextColored(ImVec4(1,0.45f,0.35f,1), "%s", snapshot->error.c_str()); }
                ImGui::TableSetColumnIndex(3); ImGui::Text("%.2f 秒前%s", (std::max)(0.0, now - snapshot->timestamp), snapshot->usedDefault ? " (既定値)" : "");
            }
            ImGui::EndTable();
        }
        if (component.GetPinValues().empty()) { ImGui::TextDisabled("まだ値が記録されていません。"); }
        ImGui::EndChild();
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("実行時変数")) {
        const auto variables = component.GetRuntimeVariables();
        ImGui::BeginChild("VisualScriptRuntimeVariables", ImVec2(0,160), true);
        if (ImGui::BeginTable("RuntimeVariablesTable", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("変数名"); ImGui::TableSetupColumn("現在値"); ImGui::TableHeadersRow();
            for (const auto& [name, value] : variables) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(name.c_str());
                ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(FormatDebugValue(value, component).c_str());
            }
            ImGui::EndTable();
        }
        if (variables.empty()) { ImGui::TextDisabled("初期化された実行時変数はありません。"); }
        ImGui::EndChild();
        ImGui::EndTabItem();
    }
    if(ImGui::BeginTabItem("関数の値")) {
        for(const auto& frame:component.GetFunctionStack()) {
            if(ImGui::Selectable((frame.name+" / 呼出#"+std::to_string(frame.callId)).c_str()))NavigateGraph(frame.graphId);
        }
        const auto found=component.GetLastFunctionValues().find(activeGraphId_);
        if(found==component.GetLastFunctionValues().end())ImGui::TextDisabled("この関数はまだ実行されていません。");
        else {
            const auto& snapshot=found->second;ImGui::Text("%s / 呼出#%llu",snapshot.name.c_str(),static_cast<unsigned long long>(snapshot.callId));
            const auto values=[&](const char* label,const auto& entries){ImGui::TextUnformatted(label);for(const auto& [name,value]:entries){VisualScriptRuntime::DebugValue debug;debug.type=value.type;debug.boolean=value.boolean;debug.number=value.number;debug.vector=value.vector;debug.objectId=value.objectId;ImGui::Text("%s: %s",name.c_str(),FormatDebugValue(debug,component).c_str());}};
            ImGui::BeginChild("FunctionRuntimeValues",ImVec2(0,160),true);values("引数",snapshot.arguments);values("ローカル変数",snapshot.locals);values("戻り値",snapshot.results);ImGui::EndChild();
        }
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
#else
    (void)component;
#endif
}

void VisualScriptEditor::DrawRuntimeErrors(VisualScriptComponent& component) {
#ifdef USE_IMGUI
    const auto* error = component.GetLastRuntimeError();
    if (!component.GetLastError().empty() && (error == nullptr || error->message != component.GetLastError())) {
        ImGui::TextColored(ImVec4(1,0.45f,0.35f,1), "実行・ファイル状態: %s", component.GetLastError().c_str());
    }
    if (error == nullptr) { return; }
    ImGui::TextColored(ImVec4(1,0.45f,0.35f,1), "最後の実行エラー");
    ImGui::TextWrapped("%s", VisualScriptRuntime::FormatRuntimeError(*error).c_str());
    const auto* errorGraph=component.GetGraph().FindGraph(error->graphId);
    const auto* node=errorGraph?errorGraph->FindNode(error->nodeId):nullptr;
    ImGui::BeginDisabled(!error->hasNode || node == nullptr || node->type != error->nodeType);
    if (ImGui::SmallButton("エラーノードへ移動###SelectRuntimeErrorNode")) { NavigateGraph(error->graphId,error->nodeId); }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::SmallButton("エラーを消去###ClearRuntimeErrors")) { component.ClearRuntimeErrors(); return; }
    if (ImGui::CollapsingHeader("エラー履歴###VisualScriptRuntimeErrors")) {
        ImGui::BeginChild("RuntimeErrorList", ImVec2(0,120), true, ImGuiWindowFlags_HorizontalScrollbar);
        const auto& errors = component.GetRuntimeErrors();
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(errors.size()));
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto& item = errors[errors.size() - 1 - static_cast<size_t>(i)];
                std::string label = "フレーム " + std::to_string(item.frame) + " / " + item.ownerName +
                    " / ノード#" + std::to_string(item.nodeId) + " / " + item.message;
                std::replace(label.begin(), label.end(), '\n', ' ');
                std::replace(label.begin(), label.end(), '\r', ' ');
                ImGui::PushID(static_cast<int>(item.sequence));
                if (ImGui::Selectable(label.c_str(), IsNodeSelected(item.nodeId))) {
                    const auto* location=component.GetGraph().FindGraph(item.graphId);
                    const auto* selected=location?location->FindNode(item.nodeId):nullptr;
                    if (item.hasNode && selected != nullptr && selected->type == item.nodeType) { NavigateGraph(item.graphId,item.nodeId); }
                }
                if (ImGui::IsItemHovered()) { ImGui::SetTooltip("%s", VisualScriptRuntime::FormatRuntimeError(item).c_str()); }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
    }
#else
    (void)component;
#endif
}

void VisualScriptEditor::DrawKeyPicker(VisualScriptGraph& graph, bool justOpened) {
#ifdef USE_IMGUI
    ImGui::SetNextWindowSizeConstraints(ImVec2(580.0f, 0.0f), ImVec2(760.0f, 480.0f));
    if (!ImGui::BeginPopup("VisualScriptKeyPicker")) { return; }
    VisualScriptNode* node = graph.FindNode(keyPickerNodeId_);
    if (node == nullptr || (node->type != VisualScriptNodeType::KeyPressed && node->type != VisualScriptNodeType::KeyTriggered)) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    ImGui::TextUnformatted("使用するキーを選んでください");
    ImGui::Text("現在のキー: %s", GetKeyName(node->key).c_str());
    constexpr const char* categories[] = {"操作キー", "英数字", "修飾キー", "Fキー", "テンキー・記号"};
    int currentCategory = 0;
    for (const KeyChoice& choice : GetKeyChoices()) {
        if (choice.code == node->key) { currentCategory = choice.category; break; }
    }
    if (ImGui::BeginTabBar("KeyCategories", ImGuiTabBarFlags_FittingPolicyScroll)) {
        for (int category = 0; category < static_cast<int>(std::size(categories)); ++category) {
            const ImGuiTabItemFlags flags = justOpened && category == currentCategory ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
            if (!ImGui::BeginTabItem(categories[category], nullptr, flags)) { continue; }
            constexpr int columns = 5;
            const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * (columns - 1)) / columns;
            int column = 0;
            for (const KeyChoice& choice : GetKeyChoices()) {
                if (choice.category != category) { continue; }
                if (column++ % columns != 0) { ImGui::SameLine(); }
                ImGui::PushID(choice.code);
                const bool selected = node->key == choice.code;
                if (ImGui::Selectable(choice.name.c_str(), selected, ImGuiSelectableFlags_None, ImVec2(width, ImGui::GetFrameHeight()))) {
                    if (!selected) {
                        PushUndo(graph);
                        node->key = choice.code;
                        status_ = "キーを " + choice.name + " に変更しました。";
                    }
                    ImGui::CloseCurrentPopup();
                }
                if (justOpened && selected) { ImGui::SetItemDefaultFocus(); }
                ImGui::PopID();
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::EndPopup();
#else
    (void)graph;
    (void)justOpened;
#endif
}

void VisualScriptEditor::DrawVariables(VisualScriptGraph& graph) {
#ifdef USE_IMGUI
    if(!ImGui::CollapsingHeader("変数###VisualScriptVariables"))return;
    for(const auto& [type,label]:std::array<std::pair<VisualScriptValueType,const char*>,4>{{
        {VisualScriptValueType::Boolean,"boolを追加###AddBoolVariable"},{VisualScriptValueType::Float,"floatを追加###AddFloatVariable"},{VisualScriptValueType::Vector3,"Vector3を追加###AddVectorVariable"},{VisualScriptValueType::GameObject,"GameObjectを追加###AddObjectVariable"}}}){
        if(ImGui::Button(label)){PushUndo(graph);graph.AddVariable(type);}ImGui::SameLine();
    }
    ImGui::NewLine();ImGui::TextDisabled("公開した変数はInspectorでGameObjectごとに設定できます。");
    size_t remove=graph.GetVariables().size();
    for(size_t index=0;index<graph.GetVariables().size();++index){
        auto& v=graph.GetVariables()[index];const auto id=VisualScriptParameters::VariableId(v);ImGui::PushID(id.c_str());
        const auto control=[&](auto&& draw){const auto before=graph;const auto original=v;const bool changed=draw();std::string error;if(changed&&!VisualScriptParameters::ValidateDefinition(v,error)){v=original;status_=error;}if(ImGui::IsItemActivated())PushUndo(before);};
        std::array<char,129> name{};std::copy_n(v.name.data(),(std::min)(v.name.size(),name.size()-1),name.data());ImGui::SetNextItemWidth(170);
        control([&]{if(!ImGui::InputText("###VariableName",name.data(),name.size()))return false;std::string error;if(!graph.RenameVariable(v.name,name.data(),error))status_=error;return true;});
        ImGui::SameLine();ImGui::SetNextItemWidth(v.type==VisualScriptValueType::Vector3?260.f:130.f);
        switch(v.type){
        case VisualScriptValueType::Boolean:control([&]{return ImGui::Checkbox("###VariableBool",&v.boolValue);});break;
        case VisualScriptValueType::Float:control([&]{return ImGui::DragFloat("###VariableFloat",&v.floatValue,v.metadata.step,v.metadata.hasRange?v.metadata.minimum:0,v.metadata.hasRange?v.metadata.maximum:0,"%.3f",v.metadata.hasRange?ImGuiSliderFlags_AlwaysClamp:0);});break;
        case VisualScriptValueType::Vector3:control([&]{return ImGui::DragFloat3("###VariableVector",&v.vectorValue.x,v.metadata.step);});break;
        case VisualScriptValueType::GameObject:ImGui::TextDisabled("Inspectorで参照を設定");break;
        default:break;
        }
        ImGui::SameLine();ImGui::TextDisabled("%s",VisualScriptGraph::GetValueTypeName(v.type));ImGui::SameLine();if(ImGui::SmallButton("削除"))remove=index;
        if(graph.GetGraphId()=="main")control([&]{return ImGui::Checkbox("インスペクターに公開###VariableExposed",&v.metadata.exposed);});
        else ImGui::TextDisabled("ローカル変数：呼び出しごとに初期化");
        if(ImGui::TreeNode(graph.GetGraphId()=="main"?"公開設定###VariableMetadata":"変数の設定###VariableMetadata")){
            ImGui::TextDisabled("ID: %s",id.c_str());
            int type=v.type==VisualScriptValueType::Boolean?0:v.type==VisualScriptValueType::Float?1:v.type==VisualScriptValueType::Vector3?2:3;
            const char* types[]={"Boolean","Float","Vector3","GameObject"};control([&]{if(!ImGui::Combo("型###VariableType",&type,types,4))return false;const VisualScriptValueType values[]={VisualScriptValueType::Boolean,VisualScriptValueType::Float,VisualScriptValueType::Vector3,VisualScriptValueType::GameObject};v.type=values[type];if(v.type!=VisualScriptValueType::Float)v.metadata.hasRange=false;return true;});
            const auto text=[&](const char* label,std::string& value,size_t capacity){std::vector<char> buffer(capacity,0);std::copy_n(value.data(),(std::min)(value.size(),buffer.size()-1),buffer.data());control([&]{const bool changed=ImGui::InputText(label,buffer.data(),buffer.size());if(changed)value=buffer.data();return changed;});};
            text("表示名###VariableDisplayName",v.metadata.displayName,129);text("説明###VariableDescription",v.metadata.description,2049);text("カテゴリ###VariableCategory",v.metadata.category,129);
            control([&]{return ImGui::DragFloat("編集刻み###VariableStep",&v.metadata.step,.01f,.0001f,1000000,"%.4f",ImGuiSliderFlags_AlwaysClamp);});
            if(v.type==VisualScriptValueType::Float){
                control([&]{if(!ImGui::Checkbox("範囲を指定###VariableHasRange",&v.metadata.hasRange))return false;if(v.metadata.hasRange){v.metadata.minimum=(std::min)(v.metadata.minimum,v.floatValue);v.metadata.maximum=(std::max)(v.metadata.maximum,v.floatValue);}return true;});
                ImGui::BeginDisabled(!v.metadata.hasRange);
                control([&]{return ImGui::DragFloat("最小値###VariableMinimum",&v.metadata.minimum,v.metadata.step);});control([&]{return ImGui::DragFloat("最大値###VariableMaximum",&v.metadata.maximum,v.metadata.step);});ImGui::EndDisabled();
            }
            ImGui::TreePop();
        }
        ImGui::Separator();ImGui::PopID();
    }
    if(remove<graph.GetVariables().size()){PushUndo(graph);graph.RemoveVariable(remove);status_="変数を削除しました。個別設定は未適用として保持します。";}
#else
    (void)graph;
#endif
}

void VisualScriptEditor::PushUndo(const VisualScriptGraph& graph) {
    constexpr size_t kMaximumHistory = 100;
    authoringHighlights_.clear();
    if(document_&&graph.GetGraphId()!="main") {
        auto snapshot=*document_;if(auto* body=snapshot.FindGraph(graph.GetGraphId()))*body=graph;undoStack_.push_back(std::move(snapshot));
    } else undoStack_.push_back(graph);
    if (undoStack_.size() > kMaximumHistory) {
        undoStack_.erase(undoStack_.begin());
    }
    redoStack_.clear();
}

bool VisualScriptEditor::Undo(VisualScriptGraph& graph) {
    authoringHighlights_.clear(); authoringPreview_ = {}; authoringChanges_.clear();
    if (undoStack_.empty()) {
        return false;
    }
    auto& root=document_?*document_:graph;
    redoStack_.push_back(root);
    root = std::move(undoStack_.back());
    undoStack_.pop_back();
    draggingSourceNodeId_ = 0;
    nodeDragAnchorId_ = 0;
    nodeBodyDragCapture_ = false;
    nodeDragSelection_.clear();
    marqueeSelecting_ = false;
    if(!root.FindGraph(activeGraphId_))activeGraphId_="main";
    PruneSelection(ActiveGraph(root));
    status_ = "Visual Scriptの操作を元に戻しました。";
    return true;
}

bool VisualScriptEditor::Redo(VisualScriptGraph& graph) {
    authoringHighlights_.clear(); authoringPreview_ = {}; authoringChanges_.clear();
    if (redoStack_.empty()) {
        return false;
    }
    auto& root=document_?*document_:graph;
    undoStack_.push_back(root);
    root = std::move(redoStack_.back());
    redoStack_.pop_back();
    draggingSourceNodeId_ = 0;
    nodeDragAnchorId_ = 0;
    nodeBodyDragCapture_ = false;
    nodeDragSelection_.clear();
    marqueeSelecting_ = false;
    if(!root.FindGraph(activeGraphId_))activeGraphId_="main";
    PruneSelection(ActiveGraph(root));
    status_ = "Visual Scriptの操作をやり直しました。";
    return true;
}

bool VisualScriptEditor::IsNodeSelected(int nodeId) const {
    return std::find(selectedNodeIds_.begin(), selectedNodeIds_.end(), nodeId) != selectedNodeIds_.end();
}

void VisualScriptEditor::ClearSelection() {
    selectedCommentIds_.clear();
    selectedNodeIds_.clear();
    selectedNodeId_ = 0;
}

void VisualScriptEditor::SelectNode(int nodeId, bool additive, bool toggle) {
    if (!additive) { ClearSelection(); }
    const auto found = std::find(selectedNodeIds_.begin(), selectedNodeIds_.end(), nodeId);
    if (found != selectedNodeIds_.end()) {
        if (toggle) { selectedNodeIds_.erase(found); }
    } else {
        selectedNodeIds_.push_back(nodeId);
    }
    selectedNodeId_ = selectedNodeIds_.empty() ? 0 : selectedNodeIds_.back();
}

void VisualScriptEditor::RequestNodeFocus(const VisualScriptGraph& graph, int nodeId) {
    if(document_&&graph.GetGraphId()!=activeGraphId_){NavigateGraph(graph.GetGraphId(),nodeId);return;}
    const auto* node = graph.FindNode(nodeId);
    if (node == nullptr) { return; }
    SelectNode(nodeId);
    pendingFocusNodeId_ = nodeId;
    pendingFocusNodeType_ = node->type;
    marqueeSelecting_ = canvasPanning_ = nodeBodyDragCapture_ = false;
    draggingSourceNodeId_ = 0;
}

void VisualScriptEditor::PruneSelection(const VisualScriptGraph& graph) {
    std::erase_if(selectedCommentIds_, [&graph](int id) { return !graph.FindCommentFrame(id); });
    selectedNodeIds_.erase(std::remove_if(selectedNodeIds_.begin(), selectedNodeIds_.end(),
        [&graph](int id) { return graph.FindNode(id) == nullptr; }), selectedNodeIds_.end());
    selectedNodeId_ = selectedNodeIds_.empty() ? 0 : selectedNodeIds_.back();
}

void VisualScriptEditor::DeleteSelectedNodes(VisualScriptGraph& graph) {
    PruneSelection(graph);
    if (SelectionEmpty()) { return; }
    PushUndo(graph);
    for (int id : selectedCommentIds_) { graph.RemoveCommentFrame(id); }
    const size_t count = selectedNodeIds_.size();
    const size_t frameCount = selectedCommentIds_.size();
    for (int id : selectedNodeIds_) { const auto* node=graph.FindNode(id);if(node&&node->type!=VisualScriptNodeType::FunctionEntry)graph.RemoveNode(id); }
    ClearSelection();
    draggingSourceNodeId_ = nodeDragAnchorId_ = 0;
    nodeBodyDragCapture_ = false;
    nodeDragSelection_.clear();
    nodeDragChanged_ = marqueeSelecting_ = false;
    status_ = std::to_string(count) + "個のノードと接続、" + std::to_string(frameCount) + "個の枠を削除しました。";
}

void VisualScriptEditor::CopySelectedNodes(const VisualScriptGraph& graph) {
    if (SelectionEmpty()) { return; }
    std::vector<int> ids = selectedNodeIds_;
    clipboardComments_.clear();
    for (int id : selectedCommentIds_) {
        if (const auto* frame = graph.FindCommentFrame(id)) {
            clipboardComments_.push_back(*frame);
            ids.insert(ids.end(), frame->memberNodeIds.begin(), frame->memberNodeIds.end());
        }
    }
    clipboardNodes_.clear(); clipboardLinks_.clear();
    const auto included = [&](int id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); };
    for (const auto& node : graph.GetNodes()) { if (included(node.id)&&node.type!=VisualScriptNodeType::FunctionEntry) { clipboardNodes_.push_back(node); } }
    for (const auto& link : graph.GetLinks()) { if (included(link.sourceNodeId) && included(link.targetNodeId)) { clipboardLinks_.push_back(link); } }
    pasteOffset_ = 0;
    status_ = "ノード・枠・選択内の接続をコピーしました。";
}

void VisualScriptEditor::PasteNodes(VisualScriptGraph& graph) {
    if (clipboardNodes_.empty() && clipboardComments_.empty()) { return; }
    const auto before = graph;
    auto edited = graph;
    const float offsetStep=gridSnapEnabled_?gridSpacing_:30.f;
    pasteOffset_ += offsetStep;
    std::unordered_map<int,int> ids;
    std::vector<int> nodes,frames;
    std::unordered_map<std::string, std::string> stateIds;
    for (const auto& original : clipboardNodes_) {
        auto& pasted = edited.AddNode(original.type);
        const int id = pasted.id;
        const auto identity = pasted.authoringId;
        pasted = original;
        pasted.id = id;
        pasted.authoringId = identity;
        pasted.x += pasteOffset_; pasted.y += pasteOffset_;
        if (pasted.type == VisualScriptNodeType::EventState) {
            pasted.stringValue = VisualScriptParameters::NewId();
            stateIds[original.stringValue] = pasted.stringValue;
            int count = 0;
            for (const auto& n : edited.GetNodes())
                if (n.type == VisualScriptNodeType::EventState && n.id != id)
                    ++count;
            pasted.key = count == 0 ? 1 : 0;
            pasted.name = original.name;
            int suffix = 1;
            while (
                std::any_of(edited.GetNodes().begin(), edited.GetNodes().end(), [&](const auto& n) {
                    return n.id != id && n.type == VisualScriptNodeType::EventState &&
                           n.name == pasted.name;
                }))
                pasted.name = original.name + " コピー " + std::to_string(suffix++);
        }
        ids.emplace(original.id,id); nodes.push_back(id);
    }
    for (const auto& link : clipboardLinks_) {
        if (ids.contains(link.sourceNodeId) && ids.contains(link.targetNodeId)) {
            edited.Connect(ids.at(link.sourceNodeId),link.sourcePinIndex,ids.at(link.targetNodeId),link.targetPinIndex);
        }
    }
    for (int id : nodes) {
        auto* n = edited.FindNode(id);
        if (n->type == VisualScriptNodeType::ChangeState ||
            n->type == VisualScriptNodeType::IsState) {
            const int targetPin = n->type == VisualScriptNodeType::ChangeState ? 1 : 0;
            const auto* targetLink = edited.FindInputLink(n->id, targetPin);
            const auto* targetSource =
                targetLink ? edited.FindNode(targetLink->sourceNodeId) : nullptr;
            if (targetSource && targetSource->type != VisualScriptNodeType::Self)
                continue;
            auto found = stateIds.find(n->stringValue);
            if (found == stateIds.end())
                for (const auto& original : clipboardNodes_)
                    if (original.type == VisualScriptNodeType::EventState &&
                        original.name == n->stringValue) {
                        found = stateIds.find(original.stringValue);
                        break;
                    }
            if (found != stateIds.end())
                n->stringValue = found->second;
        }
    }
    for (const auto& original : clipboardComments_) {
        auto& frame = edited.AddCommentFrame(); const int id = frame.id; frame = original; frame.id = id;
        frame.x += pasteOffset_; frame.y += pasteOffset_; frame.memberNodeIds.clear();
        for (int member : original.memberNodeIds) { if (ids.contains(member)) { frame.memberNodeIds.push_back(ids.at(member)); } }
        frames.push_back(id);
    }
    if(gridSnapEnabled_){float dx=0,dy=0;SnapMoveDelta(edited,frames,nodes,0,dx,dy);edited.MoveCommentSelection(frames,nodes,dx,dy);}
    const auto errors = VisualScriptAuthoring::Validate(edited,false);
    if (!errors.empty()) { status_ = errors.front(); pasteOffset_ -= offsetStep; return; }
    PushUndo(before); graph = std::move(edited); ClearSelection();
    selectedNodeIds_ = std::move(nodes); selectedCommentIds_ = std::move(frames);
    selectedNodeId_ = selectedNodeIds_.empty() ? 0 : selectedNodeIds_.back();
    status_ = "ノード・枠・接続を貼り付けました。";
}

void VisualScriptEditor::DuplicateSelectedNodes(VisualScriptGraph& graph) {
    PruneSelection(graph);
    if (SelectionEmpty()) { return; }
    // Duplicating a group must not replace what the user last copied.
    auto savedComments = clipboardComments_;
    auto savedNodes = clipboardNodes_;
    auto savedLinks = clipboardLinks_;
    const float savedOffset = pasteOffset_;
    CopySelectedNodes(graph);
    PasteNodes(graph);
    clipboardComments_ = std::move(savedComments);
    clipboardNodes_ = std::move(savedNodes);
    clipboardLinks_ = std::move(savedLinks);
    pasteOffset_ = savedOffset;
    status_ = std::to_string(selectedNodeIds_.size()) + "個のノードを接続ごと複製しました。";
}

float VisualScriptEditor::GridCoordinate(float value) const {
    return std::round(value / gridSpacing_) * gridSpacing_;
}

void VisualScriptEditor::SnapMoveDelta(const VisualScriptGraph& graph,
                                       const std::vector<int>& frames,
                                       const std::vector<int>& nodes, int anchorId, float& dx,
                                       float& dy) const {
    std::set<int> members(nodes.begin(), nodes.end());
    for (int id : frames)
        if (const auto* frame = graph.FindCommentFrame(id); frame && frame->moveMembers)
            members.insert(frame->memberNodeIds.begin(), frame->memberNodeIds.end());
    float lowX = -1000000, lowY = -1000000, highX = 1000000, highY = 1000000;
    float anchorX = 1000000, anchorY = 1000000;
    bool found = false;
    const auto constrain = [&](float x, float y, float width, float height) {
        lowX = (std::max)(lowX, -x);
        lowY = (std::max)(lowY, -y);
        highX = (std::min)(highX, 1000000 - x - width);
        highY = (std::min)(highY, 1000000 - y - height);
    };
    for (int id : members)
        if (const auto* node = graph.FindNode(id)) {
            constrain(node->x, node->y, kNodeWidth, VisualScriptGraph::GetNodeHeight(*node));
            anchorX = (std::min)(anchorX, node->x);
            anchorY = (std::min)(anchorY, node->y);
            found = true;
        }
    for (int id : frames)
        if (const auto* frame = graph.FindCommentFrame(id))
            constrain(frame->x, frame->y, frame->width, frame->height);
    // Dragged nodes anchor at their own origin. Groups anchor at member bounds so
    // moving the title preserves already aligned member nodes and all relative offsets.
    if (anchorId > 0) {
        if (const auto* node = graph.FindNode(anchorId)) {
            anchorX = node->x;
            anchorY = node->y;
            found = true;
        }
    } else if (anchorId < 0) {
        if (const auto* frame = graph.FindCommentFrame(-anchorId)) {
            float x = 1000000, y = 1000000;
            bool member = false;
            if (frame->moveMembers)
                for (int id : frame->memberNodeIds)
                    if (const auto* node = graph.FindNode(id)) {
                        x = (std::min)(x, node->x);
                        y = (std::min)(y, node->y);
                        member = true;
                    }
            anchorX = member ? x : frame->x;
            anchorY = member ? y : frame->y;
            found = true;
        }
    }
    if (!found)
        for (int id : frames)
            if (const auto* frame = graph.FindCommentFrame(id)) {
                anchorX = (std::min)(anchorX, frame->x);
                anchorY = (std::min)(anchorY, frame->y);
                found = true;
            }
    if (!found)
        return;
    const auto snap = [&](float anchor, float delta, float low, float high) {
        if (low > high)
            return delta;
        const float first = std::ceil((anchor + low) / gridSpacing_) * gridSpacing_;
        const float last = std::floor((anchor + high) / gridSpacing_) * gridSpacing_;
        return first <= last ? std::clamp(GridCoordinate(anchor + delta), first, last) - anchor
                             : std::clamp(delta, low, high);
    };
    dx = snap(anchorX, dx, lowX, highX);
    dy = snap(anchorY, dy, lowY, highY);
}

void VisualScriptEditor::FitFrameToGrid(VisualScriptGraph& graph, int frameId, bool force) const {
    if (!graph.FitCommentFrame(frameId))
        return;
    if (!gridSnapEnabled_ && !force)
        return;
    auto* frame = graph.FindCommentFrame(frameId);
    if (!frame)
        return;
    const float right = std::ceil((frame->x + frame->width) / gridSpacing_) * gridSpacing_;
    const float bottom = std::ceil((frame->y + frame->height) / gridSpacing_) * gridSpacing_;
    frame->x = std::floor(frame->x / gridSpacing_) * gridSpacing_;
    frame->y = std::floor(frame->y / gridSpacing_) * gridSpacing_;
    frame->width = right - frame->x;
    frame->height = bottom - frame->y;
}

void VisualScriptEditor::AlignSelectionToGrid(VisualScriptGraph& graph) {
    if (executionLocked_)
        return;
    PruneSelection(graph);
    auto edited = graph;
    const bool all = SelectionEmpty();
    std::set<int> members(selectedNodeIds_.begin(), selectedNodeIds_.end());
    std::vector<int> frames = selectedCommentIds_;
    if (all) {
        for (const auto& node : graph.GetNodes())
            members.insert(node.id);
        frames.clear();
        for (const auto& frame : graph.GetCommentFrames())
            frames.push_back(frame.id);
    }
    for (int id : frames)
        if (const auto* frame = graph.FindCommentFrame(id); frame && frame->moveMembers)
            members.insert(frame->memberNodeIds.begin(), frame->memberNodeIds.end());
    for (int id : members)
        if (auto* node = edited.FindNode(id)) {
            node->x = (std::max)(0.f, GridCoordinate(node->x));
            node->y = (std::max)(0.f, GridCoordinate(node->y));
        }
    for (int id : frames)
        if (auto* frame = edited.FindCommentFrame(id)) {
            if (frame->moveMembers && !frame->memberNodeIds.empty())
                FitFrameToGrid(edited, id, true);
            else {
                frame->x = (std::max)(0.f, GridCoordinate(frame->x));
                frame->y = (std::max)(0.f, GridCoordinate(frame->y));
                frame->width = (std::max)(std::ceil(180 / gridSpacing_) * gridSpacing_,
                                          GridCoordinate(frame->width));
                frame->height = (std::max)(std::ceil(100 / gridSpacing_) * gridSpacing_,
                                           GridCoordinate(frame->height));
            }
        }
    const auto issues = VisualScriptAuthoring::Validate(edited, false);
    if (!issues.empty()) {
        status_ = issues.front();
        return;
    }
    if (edited.ToJson() == graph.ToJson()) {
        status_ = "すでにグリッドに揃っています。";
        return;
    }
    PushUndo(graph);
    graph = std::move(edited);
    status_ = "グリッドに揃えました。Ctrl+Zで戻せます。";
}

void VisualScriptEditor::BeginNodeDrag(const VisualScriptGraph& graph, int nodeId) {
    nodeDragStartGraph_ = graph;
    nodeDragSelection_ = selectedNodeIds_;
    nodeDragComments_ = selectedCommentIds_;
    nodeDragAnchorId_ = nodeId;
    nodeDragChanged_ = false;
}

void VisualScriptEditor::UpdateNodeDrag(VisualScriptGraph& graph) {
#ifdef USE_IMGUI
    if (nodeDragAnchorId_ == 0) {
        return;
    }
    const ImVec2 mouseDelta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
    if (mouseDelta.x == 0 && mouseDelta.y == 0 && !nodeDragChanged_)
        return;
    float deltaX = mouseDelta.x / canvasZoom_, deltaY = mouseDelta.y / canvasZoom_;
    if (gridSnapEnabled_ && !ImGui::GetIO().KeyAlt)
        SnapMoveDelta(nodeDragStartGraph_, nodeDragComments_, nodeDragSelection_, nodeDragAnchorId_,
                      deltaX, deltaY);
    auto moved = nodeDragStartGraph_;
    moved.MoveCommentSelection(nodeDragComments_, nodeDragSelection_, deltaX, deltaY);
    bool changed = false;
    for (const auto& value : moved.GetNodes()) {
        if (auto* target = graph.FindNode(value.id)) {
            const auto* old = nodeDragStartGraph_.FindNode(value.id);
            changed = changed || value.x != old->x || value.y != old->y;
            target->x = value.x;
            target->y = value.y;
        }
    }
    for (const auto& value : moved.GetCommentFrames()) {
        if (auto* target = graph.FindCommentFrame(value.id)) {
            const auto* old = nodeDragStartGraph_.FindCommentFrame(value.id);
            changed = changed || value.x != old->x || value.y != old->y;
            target->x = value.x;
            target->y = value.y;
        }
    }
    nodeDragChanged_ = changed;
#else
    (void)graph;
#endif
}

void VisualScriptEditor::ArrangeNodes(VisualScriptGraph& graph) {
    PruneSelection(graph);
    if (SelectionEmpty() && !graph.GetCommentFrames().empty()) { ArrangeCommentBlocks(graph); return; }
    for (int id : selectedCommentIds_) {
        if (const auto* frame = graph.FindCommentFrame(id)) {
            for (int member : frame->memberNodeIds) { if (!IsNodeSelected(member)) { selectedNodeIds_.push_back(member); } }
        }
    }
    if (!selectedCommentIds_.empty() && selectedNodeIds_.empty()) { status_ = "選択した枠にノードがありません。"; return; }
    std::vector<VisualScriptNode*> nodes;
    std::unordered_map<int, size_t> index;
    for (VisualScriptNode& node : graph.GetNodes()) {
        if (selectedNodeIds_.empty() || IsNodeSelected(node.id)) {
            index.emplace(node.id, nodes.size());
            nodes.push_back(&node);
        }
    }
    if (nodes.empty()) { status_ = "整頓するノードがありません。"; return; }
    float cellHeight=kNodeHeight;for(const auto& n:graph.GetNodes())cellHeight=(std::max)(cellHeight,VisualScriptGraph::GetNodeHeight(n));
    const size_t count = nodes.size();
    std::vector<std::vector<size_t>> edges(count);
    for (const VisualScriptLink& link : graph.GetLinks()) {
        const auto from = index.find(link.sourceNodeId), to = index.find(link.targetNodeId);
        if (from != index.end() && to != index.end()) {
            auto& outgoing = edges[from->second];
            if (std::find(outgoing.begin(), outgoing.end(), to->second) == outgoing.end()) {
                outgoing.push_back(to->second);
            }
        }
    }
    // Collapse cycles before assigning left-to-right layers. A loop stays in
    // one column, so cyclic graphs always terminate and remain editable.
    std::vector<int> visit(count, -1), low(count), component(count, -1);
    std::vector<size_t> stack;
    std::vector<bool> onStack(count, false);
    int sequence = 0, componentCount = 0;
    std::function<void(size_t)> connect = [&](size_t current) {
        visit[current] = low[current] = sequence++;
        stack.push_back(current);
        onStack[current] = true;
        for (size_t next : edges[current]) {
            if (visit[next] == -1) { connect(next); low[current] = (std::min)(low[current], low[next]); }
            else if (onStack[next]) { low[current] = (std::min)(low[current], visit[next]); }
        }
        if (low[current] != visit[current]) { return; }
        while (true) {
            const size_t member = stack.back(); stack.pop_back();
            onStack[member] = false;
            component[member] = componentCount;
            if (member == current) { break; }
        }
        ++componentCount;
    };
    for (size_t i = 0; i < count; ++i) { if (visit[i] == -1) { connect(i); } }
    std::vector<std::vector<int>> dag(componentCount);
    std::vector<int> indegree(componentCount, 0), layer(componentCount, 0), queue;
    for (size_t i = 0; i < count; ++i) {
        for (size_t next : edges[i]) {
            if (component[i] == component[next]) { continue; }
            auto& outgoing = dag[component[i]];
            if (std::find(outgoing.begin(), outgoing.end(), component[next]) == outgoing.end()) {
                outgoing.push_back(component[next]);
                ++indegree[component[next]];
            }
        }
    }
    for (int i = 0; i < componentCount; ++i) { if (indegree[i] == 0) { queue.push_back(i); } }
    for (size_t head = 0; head < queue.size(); ++head) {
        const int current = queue[head];
        for (int next : dag[current]) {
            layer[next] = (std::max)(layer[next], layer[current] + 1);
            if (--indegree[next] == 0) { queue.push_back(next); }
        }
    }
    std::vector<size_t> order;
    float left = nodes.front()->x, top = nodes.front()->y;
    for (size_t i = 0; i < count; ++i) {
        order.push_back(i);
        left = (std::min)(left, nodes[i]->x);
        top = (std::min)(top, nodes[i]->y);
    }
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        if (layer[component[a]] != layer[component[b]]) { return layer[component[a]] < layer[component[b]]; }
        if (nodes[a]->y != nodes[b]->y) { return nodes[a]->y < nodes[b]->y; }
        if (nodes[a]->x != nodes[b]->x) { return nodes[a]->x < nodes[b]->x; }
        return nodes[a]->id < nodes[b]->id;
    });
    left = (std::max)(0.0f, left);
    top = (std::max)(0.0f, top);
    if(gridSnapEnabled_){left=GridCoordinate(left);top=GridCoordinate(top);}
    struct Position { float x, y; };
    std::vector<Position> obstacles, positions(count);
    for (const auto& node : graph.GetNodes()) {
        if (index.find(node.id) == index.end()) { obstacles.push_back({node.x, node.y}); }
    }
    constexpr float horizontalGap = 80.0f, verticalGap = 64.0f;
    const float columnStep=gridSnapEnabled_?std::ceil((kNodeWidth+horizontalGap)/gridSpacing_)*gridSpacing_:kNodeWidth+horizontalGap;
    const auto nextGridY=[&](float y){return gridSnapEnabled_?std::ceil(y/gridSpacing_)*gridSpacing_:y;};
    std::vector<float> nextY(componentCount, top);
    for (size_t i : order) {
        const int column = layer[component[i]];
        const float x = left + static_cast<float>(column) * columnStep;
        float y = nextY[column];
        // Selected-only layout leaves other nodes in place and avoids them.
        bool blocked;
        do {
            blocked = false;
            for (const Position& obstacle : obstacles) {
                if (x < obstacle.x + kNodeWidth + 16.0f && x + kNodeWidth + 16.0f > obstacle.x &&
                    y < obstacle.y + cellHeight + 16.0f && y + cellHeight + 16.0f > obstacle.y) {
                    y = nextGridY(obstacle.y + cellHeight + verticalGap);
                    blocked = true;
                }
            }
        } while (blocked);
        positions[i] = {x, y};
        obstacles.push_back(positions[i]);
        nextY[column] = nextGridY(y + cellHeight + verticalGap);
    }
    bool changed = false;
    for (size_t i = 0; i < count; ++i) {
        changed = changed || nodes[i]->x != positions[i].x || nodes[i]->y != positions[i].y;
    }
    for (const auto& frame : graph.GetCommentFrames()) {
        if (!frame.memberNodeIds.empty() && std::all_of(frame.memberNodeIds.begin(),frame.memberNodeIds.end(),[&](int id){return IsNodeSelected(id);})) { changed = true; }
    }
    if (!changed) { status_ = "ノードは整頓済みです。"; return; }
    PushUndo(graph);
    for (size_t i = 0; i < count; ++i) { nodes[i]->x = positions[i].x; nodes[i]->y = positions[i].y; }
    for (auto& frame : graph.GetCommentFrames()) {
        if (!frame.memberNodeIds.empty() && std::all_of(frame.memberNodeIds.begin(),frame.memberNodeIds.end(),[&](int id){return IsNodeSelected(id);})) { FitFrameToGrid(graph,frame.id); }
    }
    status_ = std::to_string(count) + "個のノードを接続順に整頓しました。 (Ctrl+Zで戻せます)";
}


void VisualScriptEditor::DrawPinSocket(VisualScriptComponent& component, const VisualScriptNode& node,
    int index, bool input, float originX, float originY) {
#ifdef USE_IMGUI
    auto& graph = ActiveGraph(component.GetGraph());
    const auto& pins = input ? VisualScriptGraph::GetInputPins(node) : VisualScriptGraph::GetOutputPins(node);
    const ImVec2 pin = input ? GetInputPosition(node, index, originX, originY, canvasZoom_) : GetOutputPosition(node, index, originX, originY, canvasZoom_);
    const bool dragging = !executionLocked_ && draggingSourceNodeId_ != 0;
    using Direction = VisualScriptGraph::PinDirection;
    const auto check = dragging ? graph.CanConnect(
        {draggingSourceNodeId_,draggingSourcePinIndex_,draggingSourceIsInput_ ? Direction::Input : Direction::Output,{}},
        {node.id,index,input ? Direction::Input : Direction::Output,{}}) : VisualScriptGraph::ConnectionCheck{};
    const bool compatible = check.allowed;
    const bool anchor = dragging && draggingSourceNodeId_ == node.id && draggingSourcePinIndex_ == index && draggingSourceIsInput_ == input;
    ImU32 color = GetPinColor(pins[index].type);
    if (dragging && !compatible && !anchor) { color = (color & 0x00ffffffu) | IM_COL32(0,0,0,85); }
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddCircleFilled(pin, 6.0f * canvasZoom_, color);
    if (compatible) { draw->AddCircle(pin, 10.0f * canvasZoom_, IM_COL32(105,235,185,255), 0, (std::max)(1.0f, 2.0f * canvasZoom_)); }
    if (anchor) { draw->AddCircle(pin, 9.0f * canvasZoom_, IM_COL32_WHITE, 0, (std::max)(1.0f, 1.5f * canvasZoom_)); }
    ImGui::PushID(index);
    ImGui::SetCursorScreenPos(ImVec2(pin.x - 8.0f * canvasZoom_, pin.y - 8.0f * canvasZoom_));
    ImGui::InvisibleButton(input ? "InputSocket" : "OutputSocket", ImVec2(16.0f * canvasZoom_,16.0f * canvasZoom_));
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if (hovered) {
        hoveredValueNodeId_ = node.id; hoveredValuePinIndex_ = index; hoveredValuePinIsOutput_ = !input;
        if (dragging && !anchor) {
            connectionHint_ = compatible
                                  ? (check.ReplacesExisting() ? "接続可能（既存の接続を置換）"
                                     : check.alreadyConnected ? "接続済み"
                                                              : "接続可能")
                                  : check.error;
            if (!compatible) {
                const auto* source = graph.FindNode(draggingSourceNodeId_);
                if (source && source->type == VisualScriptNodeType::GetMaterialColor &&
                    !draggingSourceIsInput_ && input &&
                    pins[index].type == VisualScriptValueType::Float) {
                    connectionHint_ = "ここには数値が必要です。色の明るさへ変換できます。";
                    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                        repairSource_ = source->id;
                        repairTarget_ = node.id;
                        repairInput_ = index;
                        repairGraphId_ = graph.GetGraphId();
                    }
                }
            }
        }
    }
    if (!executionLocked_ && hovered && dragging && !anchor && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && compatible) {
        if (!check.alreadyConnected || check.ReplacesExisting()) {
            const auto before = graph; std::string error;
            if (graph.Connect(check.source,check.target,&error)) { PushUndo(before); status_ = "ノードを接続しました。"; }
            else { status_ = error; }
        }
        draggingSourceNodeId_ = 0;
    }
    if (!executionLocked_ && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && input) {
        if (graph.FindInputLink(node.id,index) != nullptr) { PushUndo(graph); graph.DisconnectInput(node.id,index); status_ = "接続を解除しました。"; }
    }
    if (!executionLocked_ && ImGui::IsItemActivated()) {
        draggingSourceNodeId_ = node.id; draggingSourcePinIndex_ = index; draggingSourceIsInput_ = input;
        if (!IsNodeSelected(node.id)) { SelectNode(node.id); }
    }
    ImGui::PopID();
#else
    (void)component; (void)node; (void)index; (void)input; (void)originX; (void)originY;
#endif
}

void VisualScriptEditor::RequestNodeSearch(const VisualScriptGraph& graph, float x, float y, float screenX, float screenY,
    int nodeId, int pinIndex, bool input) {
    if (executionLocked_) { return; }
    draggingSourceNodeId_ = 0; marqueeSelecting_ = false; canvasPanning_ = false;
    nodeSearchRequested_ = true; nodeSearchOwnerId_ = currentGameObjectId_;
    nodeSearchText_.fill(0); nodeSearchSelection_ = 0; nodeSearchResults_.clear();
    nodeSearchX_ = (std::max)(0.0f,x); nodeSearchY_ = (std::max)(0.0f,y);
    nodeSearchScreenX_ = screenX; nodeSearchScreenY_ = screenY;
    nodeSearchSourceId_ = nodeId; nodeSearchSourcePin_ = pinIndex; nodeSearchSourceIsInput_ = input;
    if (const auto* node = graph.FindNode(nodeId)) { nodeSearchSourceType_ = node->type; }
}

bool VisualScriptEditor::AddSearchCandidate(VisualScriptGraph& graph, const VisualScriptGraph::NodeCandidate& candidate) {
    if (executionLocked_ || nodeSearchOwnerId_ != currentGameObjectId_) { return false; }
    const auto prospective=CandidateNode(candidate);
    if (nodeSearchSourceId_ != 0) {
        const auto* source = graph.FindNode(nodeSearchSourceId_);
        if (source == nullptr || source->type != nodeSearchSourceType_) { status_ = "接続元が変更されたため、追加を中止しました。"; return false; }
        using Direction = VisualScriptGraph::PinDirection;
        const auto check = graph.CanConnect({nodeSearchSourceId_,nodeSearchSourcePin_,nodeSearchSourceIsInput_ ? Direction::Input : Direction::Output,{}},
            {0,candidate.pinIndex,nodeSearchSourceIsInput_ ? Direction::Output : Direction::Input,candidate.type,&prospective});
        if (!check.allowed) { status_ = check.error; return false; }
    }
    const auto before = graph;
    float x = nodeSearchX_, y = nodeSearchY_;
#ifdef USE_IMGUI
    if (nodeSearchSourceId_ != 0) {
        x = (std::max)(0.0f,x - (nodeSearchSourceIsInput_ ? kNodeWidth : 0.0f));
        y = (std::max)(0.0f,y - kPinStartY - candidate.pinIndex * kPinSpacing);
    }
#endif
    if(gridSnapEnabled_){x=GridCoordinate(x);y=GridCoordinate(y);}
    int id=0;
    if(!candidate.functionId.empty()) {
        const auto* function=document_?document_->FindFunction(candidate.functionId):nullptr;if(!function){status_="関数が見つかりません。";return false;}
        id=graph.AddFunctionCall(*function,x,y).id;
    } else {
        auto& node=graph.AddNode(candidate.type,x,y);id=node.id;
        if(VisualScriptGraph::IsFunctionNode(node.type))node=prospective,node.id=id,node.x=x,node.y=y;
    }
    if (nodeSearchSourceId_ != 0) {
        std::string error;
        const bool connected = nodeSearchSourceIsInput_ ? graph.Connect(id,candidate.pinIndex,nodeSearchSourceId_,nodeSearchSourcePin_,&error) :
            graph.Connect(nodeSearchSourceId_,nodeSearchSourcePin_,id,candidate.pinIndex,&error);
        if (!connected) { graph = before; status_ = error; return false; }
    }
    PushUndo(before); SelectNode(id);
    status_ = nodeSearchSourceId_ == 0 ? "ノードを追加しました。" : "ノードを追加して接続しました。";
    return true;
}

void VisualScriptEditor::DrawAddNodeMenu(VisualScriptGraph& graph) {
#ifdef USE_IMGUI
    const bool opening = nodeSearchRequested_;
    if (opening && !executionLocked_) { ImGui::OpenPopup("AddVisualScriptNodePopup"); }
    nodeSearchRequested_ = false;
    const auto* viewport = ImGui::GetMainViewport();
    const ImVec2 maximum((std::max)(120.0f,viewport->WorkSize.x-20.0f),
        (std::max)(120.0f,viewport->WorkSize.y-20.0f));
    const ImVec2 minimum((std::min)(320.0f,maximum.x),(std::min)(300.0f,maximum.y));
    ImGui::SetNextWindowSizeConstraints(minimum,maximum);
    if (opening) {
        const ImVec2 size(std::clamp(nodeSearchWidth_,minimum.x,maximum.x),
            std::clamp(nodeSearchHeight_,minimum.y,maximum.y));
        ImGui::SetNextWindowSize(size);
        ImGui::SetNextWindowPos(ImVec2(std::clamp(nodeSearchScreenX_,viewport->WorkPos.x,(std::max)(viewport->WorkPos.x,viewport->WorkPos.x+viewport->WorkSize.x-size.x)),
            std::clamp(nodeSearchScreenY_,viewport->WorkPos.y,(std::max)(viewport->WorkPos.y,viewport->WorkPos.y+viewport->WorkSize.y-size.y))));
    }
    // BeginPopup() adds AlwaysAutoResize. Keep popup dismissal/keyboard behavior
    // through BeginPopupEx(), while allowing native edge/corner resize handles.
    if (!ImGui::BeginPopupEx(ImGui::GetID("AddVisualScriptNodePopup"),
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove)) { return; }
    const ImVec2 popupSize = ImGui::GetWindowSize();
    nodeSearchWidth_ = popupSize.x; nodeSearchHeight_ = popupSize.y;
    std::optional<VisualScriptValueType> pinType;
    bool valid = !executionLocked_ && nodeSearchOwnerId_ == currentGameObjectId_;
    if (nodeSearchSourceId_ != 0) {
        const auto* node = graph.FindNode(nodeSearchSourceId_);
        valid = valid && node != nullptr && node->type == nodeSearchSourceType_;
        if (valid) {
            const auto& pins = nodeSearchSourceIsInput_ ? VisualScriptGraph::GetInputPins(*node) : VisualScriptGraph::GetOutputPins(*node);
            valid = nodeSearchSourcePin_ >= 0 && nodeSearchSourcePin_ < static_cast<int>(pins.size());
            if (valid) { pinType = pins[nodeSearchSourcePin_].type; }
        }
    }
    if (!valid) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    if (nodeSearchSourceId_ == 0) {
        ImGui::BeginDisabled(!valid);
        if (ImGui::Button("コメント枠を追加###AddCommentFrame")) { CreateCommentFrame(graph, false, nodeSearchX_, nodeSearchY_); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine(); ImGui::BeginDisabled(selectedNodeIds_.empty());
        if (ImGui::Button("選択をグループ化###GroupFromSearch")) { CreateCommentFrame(graph, true, nodeSearchX_, nodeSearchY_); ImGui::CloseCurrentPopup(); }
        ImGui::EndDisabled(); ImGui::EndDisabled();
    }
    ImGui::TextUnformatted(pinType.has_value() ? "接続できるノードを検索" : "ノードを検索");
    if (pinType.has_value()) {
        ImGui::TextDisabled("%s / %s。確定するまで既存の接続は変わりません。",
            VisualScriptGraph::GetValueTypeName(*pinType),nodeSearchSourceIsInput_ ? "出力を選択" : "入力を選択");
    }
    if (opening) { ImGui::SetKeyboardFocusHere(); }
    ImGui::SetNextItemWidth(-1);
    const bool changed = ImGui::InputTextWithHint("###NodeSearchQuery", "名前・英語名・関連語で検索", nodeSearchText_.data(),nodeSearchText_.size(),ImGuiInputTextFlags_AutoSelectAll);
    if (changed) { nodeSearchSelection_ = 0; }
    nodeSearchResults_ = nodeSearchSourceId_ == 0 ? VisualScriptGraph::SearchNodeCatalog(nodeSearchText_.data()) :
        graph.GetConnectionCandidates(nodeSearchText_.data(),{nodeSearchSourceId_,nodeSearchSourcePin_,
            nodeSearchSourceIsInput_ ? VisualScriptGraph::PinDirection::Input : VisualScriptGraph::PinDirection::Output,{}});
    if (std::any_of(nodeSearchResults_.begin(),nodeSearchResults_.end(),[](const auto& candidate) { return candidate.replacesExisting; })) {
        ImGui::TextColored(ImVec4(1.0f,0.72f,0.3f,1.0f),"選択すると既存の接続を置き換えます。");
    }
    nodeSearchResults_ = SearchFunctions(graph, nodeSearchText_.data());
    ImGui::Checkbox("すべてのノードを検索###SearchAllVisualNodes", &searchAllNodes_);
    if (editMode_ == EditMode::Simple && !searchAllNodes_ && nodeSearchText_[0] == 0) {
        std::erase_if(nodeSearchResults_, [](const auto& c) {
            using N = VisualScriptNodeType;
            return (MaterialNodes::IsSetter(c.type) && c.type != N::SetMaterialFloat &&
                    c.type != N::SetMaterialColor) ||
                   c.type == N::SetShaderMaterial || c.type == N::PreloadMaterialTextures;
        });
    }
    const int count = static_cast<int>(nodeSearchResults_.size());
    nodeSearchSelection_ = count == 0 ? 0 : std::clamp(nodeSearchSelection_,0,count-1);
    bool scrollToSelection = changed || opening;
    if (count > 0 && ImGui::IsKeyPressed(ImGuiKey_DownArrow)) { nodeSearchSelection_ = (std::min)(count-1,nodeSearchSelection_+1); scrollToSelection = true; }
    if (count > 0 && ImGui::IsKeyPressed(ImGuiKey_UpArrow)) { nodeSearchSelection_ = (std::max)(0,nodeSearchSelection_-1); scrollToSelection = true; }
    ImGui::TextDisabled("%d 件 / ↑↓: 選択  Enter: 追加  Esc: キャンセル",count);
    ImGui::Separator();
    int chosen = -1;
    const int preview = nodeSearchSelection_;
    // Keep descriptions visible for keyboard navigation as well as mouse hover.
    const auto* previewEntry = preview >= 0 && preview < count ? VisualScriptGraph::FindNodeCatalogEntry(nodeSearchResults_[preview].type) : nullptr;
    const float descriptionTextHeight = previewEntry != nullptr ? ImGui::CalcTextSize(previewEntry->description,nullptr,false,
        (std::max)(1.0f,ImGui::GetContentRegionAvail().x)).y : ImGui::GetTextLineHeight();
    const float descriptionHeight = ImGui::GetTextLineHeightWithSpacing() + descriptionTextHeight + ImGui::GetStyle().ItemSpacing.y * 3.0f + 1.0f;
    const float resultsHeight = (std::max)(40.0f,ImGui::GetContentRegionAvail().y - descriptionHeight);
    if (ImGui::BeginChild("NodeSearchResults",ImVec2(0,resultsHeight))) {
        if (count == 0) { ImGui::TextWrapped("一致する候補がありません。検索語を短くするか、別の語で検索してください。"); }
        for (int i=0;i<count;++i) {
            const auto& candidate = nodeSearchResults_[i];
            const auto* entry = VisualScriptGraph::FindNodeCatalogEntry(candidate.type);
            const auto& categoryStyle = GetNodeCategoryStyle(candidate.type);
            std::string label = "   ";
            const auto concrete=CandidateNode(candidate);
            label += !candidate.functionId.empty()?concrete.name:(entry != nullptr ? entry->displayName : VisualScriptGraph::GetNodeDisplayName(candidate.type));
            if (pinType.has_value()) {
                const auto pins = nodeSearchSourceIsInput_ ? VisualScriptGraph::GetOutputPins(concrete) : VisualScriptGraph::GetInputPins(concrete);
                label += " → "; label += pins[candidate.pinIndex].name;
            }
            if (entry != nullptr) { label += "   ["; label += entry->category; label += "]"; }
            if (candidate.replacesExisting) { label += "（既存の接続を置換）"; }
            label += "###NodeCandidate" + std::to_string(static_cast<int>(candidate.type)) + ":" + std::to_string(candidate.pinIndex)+":"+candidate.functionId;
            const ImVec2 rowStart = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable(label.c_str(),i==nodeSearchSelection_)) { chosen=i; }
            const float markerY = rowStart.y + (ImGui::GetTextLineHeight() - 7.0f) * 0.5f;
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(rowStart.x,markerY),ImVec2(rowStart.x+7.0f,markerY+7.0f),
                ImGui::GetColorU32(categoryStyle.accent),1.5f);
            if (ImGui::IsItemHovered()) {
                if (entry != nullptr) {
                    ImGui::BeginTooltip();
                    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(categoryStyle.accent), "%s",
                                       entry->displayName);
                    if (editMode_ == EditMode::Detailed)
                        ImGui::TextDisabled("%s / %s",
                                            VisualScriptGraph::GetNodeTypeName(entry->type),
                                            entry->category);
                    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 360.0f);
                    ImGui::TextUnformatted(entry->description);
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                }
            }
            if (i==nodeSearchSelection_ && scrollToSelection) { ImGui::SetScrollHereY(); }
        }
    }
    ImGui::EndChild();
    ImGui::Separator();
    if (preview >= 0 && preview < count) {
        const auto* entry = VisualScriptGraph::FindNodeCatalogEntry(nodeSearchResults_[preview].type);
        if (entry != nullptr) {
            ImGui::TextColored(
                ImGui::ColorConvertU32ToFloat4(GetNodeCategoryStyle(entry->type).accent), "%s / %s",
                editMode_ == EditMode::Detailed ? VisualScriptGraph::GetNodeTypeName(entry->type)
                                                : entry->displayName,
                entry->category);
            ImGui::TextWrapped("%s",entry->description);
        }
    } else { ImGui::TextDisabled("候補を選ぶと説明を表示します。"); }
    if (count>0 && (ImGui::IsKeyPressed(ImGuiKey_Enter,false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter,false))) { chosen=nodeSearchSelection_; }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape,false)) { ImGui::CloseCurrentPopup(); }
    else if (chosen>=0 && chosen<count && AddSearchCandidate(graph,nodeSearchResults_[chosen])) { ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
#else
    (void)graph;
#endif
}

#ifdef USE_IMGUI
namespace {
std::string AuthoringFileDialog(bool save,const wchar_t* suggested) {
    std::array<wchar_t,32768> path{};if(save)std::copy_n(suggested,(std::min)(std::wcslen(suggested),path.size()-1),path.data());
    OPENFILENAMEW dialog{};dialog.lStructSize=sizeof(dialog);dialog.lpstrFile=path.data();dialog.nMaxFile=static_cast<DWORD>(path.size());
    dialog.lpstrFilter=L"JSON (*.json)\0*.json\0すべてのファイル (*.*)\0*.*\0";dialog.lpstrDefExt=L"json";dialog.lpstrInitialDir=L"Resources";
    dialog.Flags=OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
    if(!(save?GetSaveFileNameW(&dialog):GetOpenFileNameW(&dialog)))return {};
    const int bytes=WideCharToMultiByte(CP_UTF8,0,path.data(),-1,nullptr,0,nullptr,nullptr);if(bytes<=1)return {};
    std::string utf8(static_cast<size_t>(bytes),0);WideCharToMultiByte(CP_UTF8,0,path.data(),-1,utf8.data(),bytes,nullptr,nullptr);utf8.pop_back();return utf8;
}
int ResizeAuthoringText(ImGuiInputTextCallbackData* data) {
    if(data->EventFlag==ImGuiInputTextFlags_CallbackResize){auto* text=static_cast<std::vector<char>*>(data->UserData);text->resize(static_cast<size_t>(data->BufSize));data->Buf=text->data();}
    return 0;
}
}
#endif

void VisualScriptEditor::DrawAuthoringPanel(VisualScriptComponent& component) {
#ifdef USE_IMGUI
    using FileStatus=VisualScriptComponent::GraphFileStatus;
    auto& graph=component.GetGraph();
    const auto markChanges=[&](const std::vector<VisualScriptAuthoring::Change>& changes) {
        authoringChanges_=changes;authoringHighlights_.clear();
        for(const auto& change:changes)if(change.kind=="node_added"||change.kind=="node_changed")authoringHighlights_[change.nodeId]=change.kind=="node_added"?1:2;
    };
    const auto adoptExternal=[&](bool discard) {
        const auto before=graph;
        if(!component.LoadGraph(discard)){status_=component.GetLastError();return false;}
        const auto changes=VisualScriptAuthoring::Diff(before,graph);
        if(!changes.empty()){PushUndo(before);markChanges(changes);}
        authoringPreview_={};PruneSelection(graph);authoringFileState_=component.CheckGraphFile();
        status_="外部ファイルの変更を反映しました。Ctrl+Zで戻せます。";return true;
    };
    const auto* owner=component.GetOwner();const auto* scene=owner!=nullptr?owner->GetScene():nullptr;
    const bool playing=scene!=nullptr&&scene->IsRuntimeUpdateEnabled();
    if(ImGui::GetTime()>=authoringNextPoll_) {
        authoringNextPoll_=ImGui::GetTime()+1.0;authoringFileState_=component.CheckGraphFile();
        if(authoringAutoReload_&&!playing&&!executionLocked_&&authoringFileState_.status==FileStatus::ExternalChange&&!component.IsGraphDirty())adoptExternal(false);
    }
    const bool changedFile=authoringFileState_.status==FileStatus::Conflict||authoringFileState_.status==FileStatus::ExternalChange||authoringFileState_.status==FileStatus::Missing;
    if(changedFile||authoringFileState_.status==FileStatus::ReadError) {
        ImGui::TextColored(ImVec4(1,.7f,.35f,1),"%s",authoringFileState_.message.c_str());
        if(changedFile) {
            ImGui::BeginDisabled(executionLocked_||authoringFileState_.status==FileStatus::Missing);
            if(ImGui::Button("外部版を読み込む（ローカル変更を破棄）###AdoptExternalVisualScript"))adoptExternal(true);
            ImGui::EndDisabled();ImGui::SameLine();ImGui::BeginDisabled(executionLocked_);
            if(ImGui::Button("ローカル版で上書き保存###OverwriteExternalVisualScript")) {
                if(component.SaveGraph(true)){authoringFileState_=component.CheckGraphFile();status_="ローカル版を保存しました。";}else status_=component.GetLastError();
            }
            ImGui::EndDisabled();
        }
    }
    // Shown every frame, but working out "unsaved" means writing the whole graph: twice a second is enough.
    if(ImGui::GetTime()>=authoringDirtyNext_){authoringDirtyNext_=ImGui::GetTime()+0.5;authoringDirty_=component.IsGraphDirty();}
    const std::string header=std::string("スクリプト編集・ファイル同期")+(authoringDirty_?" *未保存":"")+"###VisualScriptAuthoring";
    if(!ImGui::CollapsingHeader(header.c_str()))return;
    ImGui::TextWrapped("仕様JSONと現在のグラフJSONをAIへ渡し、返ってきた編集JSONを検証してから一括適用します。");
    ImGui::Checkbox("未保存の変更がなければ外部更新を自動反映###AutoReloadVisualScript",&authoringAutoReload_);
    ImGui::SameLine();if(ImGui::SmallButton("外部更新を確認###CheckVisualScriptFile"))authoringNextPoll_=0;
    if(playing)ImGui::TextDisabled("再生中の自動反映は停止します。手動の適用・読込は実行時変数とタイマーを初期化します。");
    if(authoringDirty_) {
        ImGui::BeginDisabled(executionLocked_||authoringFileState_.status==FileStatus::Missing||authoringFileState_.status==FileStatus::ReadError||component.GetScriptPath().empty());
        if(ImGui::Button("未保存変更を破棄して読み直す###DiscardLocalVisualScript"))adoptExternal(true);
        ImGui::EndDisabled();
    }
    if(ImGui::Button("仕様JSONを書き出す...###ExportVisualScriptCatalog")) {
        const auto path=AuthoringFileDialog(true,L"VisualScriptNodeCatalog.json");
        if(!path.empty())try{std::string error;status_=VisualScriptAuthoring::WriteText(path,VisualScriptAuthoring::ExportCatalog(),error)?"ノード仕様を書き出しました。":error;}catch(const std::exception& e){status_=e.what();}
    }
    ImGui::SameLine();
    if(ImGui::Button("現在のグラフJSONを書き出す...###ExportVisualScriptContext")) {
        const auto path=AuthoringFileDialog(true,L"VisualScriptContext.json");
        if(!path.empty())try{std::string error;status_=VisualScriptAuthoring::WriteText(path,component.ExportAuthoringContext(),error)?"現在のグラフと参照情報を書き出しました。":error;}catch(const std::exception& e){status_=e.what();}
    }
    const auto setText=[&](const std::string& text){authoringText_.assign((std::max)(text.size()+1,size_t{4096}),0);std::copy(text.begin(),text.end(),authoringText_.begin());authoringPreview_={};};
    if(ImGui::Button("編集JSONを読み込む...###ImportVisualScriptPatch")) {
        const auto path=AuthoringFileDialog(false,L"");if(!path.empty()){std::string text,error;if(VisualScriptAuthoring::ReadText(path,text,error)&&text.find(char{0})==std::string::npos)setText(text);else status_=error.empty()?"編集JSONにNUL文字が含まれています。":error;}
    }
    ImGui::SameLine();if(ImGui::Button("貼り付け###PasteVisualScriptPatch")){const char* text=ImGui::GetClipboardText();if(text!=nullptr)setText(text);}
    ImGui::SameLine();if(ImGui::Button("空の編集JSONを作成###CreateVisualScriptPatch")) {
        using namespace VisualScriptJson;auto root=Object();root.object={{"schemaVersion",Number(1)},{"baseRevision",String(VisualScriptAuthoring::Revision(graph))},{"operations",Array()}};setText(Dump(root,true));
    }
    if(ImGui::InputTextMultiline("編集JSON###VisualScriptPatchText",authoringText_.data(),authoringText_.size(),ImVec2(-1,120),ImGuiInputTextFlags_CallbackResize,ResizeAuthoringText,&authoringText_))authoringPreview_={};
    ImGui::BeginDisabled(executionLocked_);
    if(ImGui::Button("検証・プレビュー###PreviewVisualScriptPatch")) {
        if(component.PreviewAuthoringPatch(authoringText_.data(),authoringPreview_))status_="検証が通りました。変更一覧を確認して一括適用できます。";
        else {authoringPreview_={};status_=component.GetLastError();}
    }
    ImGui::SameLine();ImGui::BeginDisabled(!authoringPreview_.valid||authoringPreview_.changes.empty());
    if(ImGui::Button("一括適用###ApplyVisualScriptPatch")) {
        const auto before=graph;const auto changes=authoringPreview_.changes;
        if(component.ApplyAuthoringPatch(authoringPreview_)) {
            if(!changes.empty()){PushUndo(before);markChanges(changes);}
            for(const auto& change:changes)if((change.kind=="node_added"||change.kind=="node_changed")&&graph.FindNode(change.nodeId)!=nullptr){RequestNodeFocus(graph,change.nodeId);break;}
            authoringPreview_={};status_="一括適用しました。保存ボタンで.vscriptへ保存できます。Ctrl+Zでまとめて戻せます。";
        } else status_=component.GetLastError();
    }
    ImGui::EndDisabled();ImGui::EndDisabled();
    ImGui::SameLine();if(ImGui::Button("変更表示をクリア###ClearVisualScriptPatch")){authoringPreview_={};authoringChanges_.clear();authoringHighlights_.clear();}
    const auto& changes=authoringPreview_.valid?authoringPreview_.changes:authoringChanges_;
    ImGui::Text("%s: %d 件",authoringPreview_.valid?"適用前の変更":"直前に反映した変更",static_cast<int>(changes.size()));
    if(!changes.empty()) {
        if(ImGui::BeginChild("VisualScriptAuthoringChanges",ImVec2(0,140),true,ImGuiWindowFlags_HorizontalScrollbar)) {
            ImGuiListClipper clipper;clipper.Begin(static_cast<int>(changes.size()));
            while(clipper.Step())for(int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) {
                const auto& change=changes[static_cast<size_t>(i)];const bool removed=change.kind.ends_with("removed"),added=change.kind.ends_with("added");
                ImGui::PushID(i);ImGui::PushStyleColor(ImGuiCol_Text,removed?ImVec4(.95f,.5f,.5f,1):added?ImVec4(.45f,.85f,.6f,1):ImVec4(.5f,.7f,.95f,1));
                if(ImGui::Selectable(change.message.c_str())&&graph.FindNode(change.nodeId)!=nullptr)RequestNodeFocus(graph,change.nodeId);
                if(ImGui::IsItemHovered()){ImGui::BeginTooltip();ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+500);ImGui::TextUnformatted(change.message.c_str());ImGui::PopTextWrapPos();ImGui::EndTooltip();}
                ImGui::PopStyleColor();ImGui::PopID();
            }
        }
        ImGui::EndChild();
    }
#else
    (void)component;
#endif
}

void VisualScriptEditor::SelectCommentFrame(int id, bool additive, bool toggle) {
    if (!additive) { ClearSelection(); }
    const auto found = std::find(selectedCommentIds_.begin(),selectedCommentIds_.end(),id);
    if (found == selectedCommentIds_.end()) { selectedCommentIds_.push_back(id); }
    else if (toggle) { selectedCommentIds_.erase(found); }
}

void VisualScriptEditor::CreateCommentFrame(VisualScriptGraph& graph, bool group, float x, float y) {
    if (executionLocked_ || (group && selectedNodeIds_.empty())) { return; }
    if (graph.GetCommentFrames().size() >= 1024) { status_ = "コメント枠の上限は1024です。"; return; }
    auto edited = graph;
    if(gridSnapEnabled_){x=GridCoordinate(x);y=GridCoordinate(y);}
    auto& frame = edited.AddCommentFrame((std::max)(0.f,x),(std::max)(0.f,y));
    const int id = frame.id;
    frame.title = group ? "グループ" : "コメント"; frame.moveMembers = group;
    if(gridSnapEnabled_){frame.width=std::ceil(frame.width/gridSpacing_)*gridSpacing_;frame.height=std::ceil(frame.height/gridSpacing_)*gridSpacing_;}
    if (group) {
        if (!edited.SetGroupMembers(id,selectedNodeIds_,status_)) { return; }
        // Leave room for the header and description even for nodes at the origin.
        float left = 1000000, top = 1000000;
        for (int member : selectedNodeIds_) { if (const auto* node = edited.FindNode(member)) { left=(std::min)(left,node->x);top=(std::min)(top,node->y); } }
        const float marginX=gridSnapEnabled_?std::ceil(24/gridSpacing_)*gridSpacing_:24;
        const float marginY=gridSnapEnabled_?std::ceil(96/gridSpacing_)*gridSpacing_:96;
        edited.MoveCommentSelection({},selectedNodeIds_,(std::max)(0.f,marginX-left),(std::max)(0.f,marginY-top));
        FitFrameToGrid(edited,id);
    }
    const auto errors = VisualScriptAuthoring::Validate(edited,false);
    if (!errors.empty()) { status_ = errors.front(); return; }
    PushUndo(graph); graph = std::move(edited); SelectCommentFrame(id,false,false);
    status_ = group ? "グループを作成しました。タイトルをドラッグするとまとめて移動します。" : "コメント枠を作成しました。タイトルのダブルクリックで編集できます。";
}

void VisualScriptEditor::EditCommentFrame(const VisualScriptGraph& graph, int id) {
    const auto* frame = graph.FindCommentFrame(id);
    if (!frame || executionLocked_) { return; }
    commentEditId_ = id; commentEditRequested_ = true;
    commentTitle_.fill(0); commentDescription_.fill(0);
    std::copy_n(frame->title.data(),(std::min)(frame->title.size(),commentTitle_.size()-1),commentTitle_.data());
    std::copy_n(frame->description.data(),(std::min)(frame->description.size(),commentDescription_.size()-1),commentDescription_.data());
    for (int i=0;i<4;++i) { commentColor_[i] = static_cast<float>((frame->color >> (i*8)) & 255u)/255.f; }
    commentMoveMembers_ = frame->moveMembers;
    commentEditRevision_ = VisualScriptAuthoring::Revision(graph);
}

bool VisualScriptEditor::DrawCommentFrames(VisualScriptGraph& graph, float originX, float originY, bool canvasHovered) {
#ifdef USE_IMGUI
    const auto& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
    const float mx = (mouse.x-originX)/canvasZoom_, my = (mouse.y-originY)/canvasZoom_;
    bool overNode = false;
    for (const auto& node : graph.GetNodes()) {
        if (mx>=node.x-9 && mx<=node.x+kNodeWidth+9 && my>=node.y && my<=node.y+VisualScriptGraph::GetNodeHeight(node)) { overNode=true;break; }
    }
    const auto selected = [&](int id) { return std::find(selectedCommentIds_.begin(),selectedCommentIds_.end(),id)!=selectedCommentIds_.end(); };
    int hoverId = 0, edges = 0;
    if (canvasHovered && !overNode) {
        const float hit = 5.f/canvasZoom_;
        for (auto it=graph.GetCommentFrames().rbegin();it!=graph.GetCommentFrames().rend();++it) {
            const auto& f=*it;
            if(mx<f.x-hit||mx>f.x+f.width+hit||my<f.y-hit||my>f.y+f.height+hit)continue;
            int mask=0;
            if(std::abs(mx-f.x)<=hit)mask|=1;
            if(std::abs(mx-f.x-f.width)<=hit)mask|=2;
            if(std::abs(my-f.y)<=hit)mask|=4;
            if(std::abs(my-f.y-f.height)<=hit)mask|=8;
            if(mask || my<=f.y+30) { hoverId=f.id;edges=mask;break; }
        }
    }
    if (!executionLocked_ && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId) && !marqueeSelecting_ &&
        !canvasPanning_ && draggingSourceNodeId_==0 && !ImGui::IsAnyItemActive()) {
        if (hoverId && nodeDragAnchorId_==0 && commentResizeId_==0) {
            if (edges) {
                const auto cursor=(edges&3)&&(edges&12)?((edges==5||edges==10)?ImGuiMouseCursor_ResizeNWSE:ImGuiMouseCursor_ResizeNESW):
                    (edges&3)?ImGuiMouseCursor_ResizeEW:ImGuiMouseCursor_ResizeNS;
                ImGui::SetMouseCursor(cursor);
            }
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !edges) {
                EditCommentFrame(graph,hoverId);
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                if(io.KeyCtrl||io.KeyShift)SelectCommentFrame(hoverId,true,io.KeyCtrl);
                else if(!selected(hoverId))SelectCommentFrame(hoverId,false,false);
                if(selected(hoverId)) {
                    nodeDragStartGraph_=graph;nodeDragChanged_=false;
                    commentDragStartX_=mx;commentDragStartY_=my;
                    if(edges){commentResizeId_=hoverId;commentResizeEdges_=edges;}
                    else{nodeDragAnchorId_=-hoverId;nodeDragSelection_=selectedNodeIds_;nodeDragComments_=selectedCommentIds_;}
                }
            }
            if(ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
                commentContextId_=hoverId;commentContextRequested_=true;
                if(!selected(hoverId))SelectCommentFrame(hoverId,true,false);
            }
        }
    }
    if(commentResizeId_ && !executionLocked_) {
        auto* frame=graph.FindCommentFrame(commentResizeId_);const auto* initial=nodeDragStartGraph_.FindCommentFrame(commentResizeId_);
        if(frame && initial && (nodeDragChanged_||ImGui::IsMouseDragging(ImGuiMouseButton_Left))) {
            const float dx=mx-commentDragStartX_,dy=my-commentDragStartY_;
            const auto edge=[&](float value,float low,float high){if(gridSnapEnabled_&&!io.KeyAlt){const float a=std::ceil(low/gridSpacing_)*gridSpacing_,b=std::floor(high/gridSpacing_)*gridSpacing_;if(a<=b)return std::clamp(GridCoordinate(value),a,b);}return std::clamp(value,low,high);};
            float left=initial->x,top=initial->y,right=left+initial->width,bottom=top+initial->height;
            if(commentResizeEdges_&1)left=edge(initial->x+dx,0.f,right-180);
            if(commentResizeEdges_&2)right=edge(initial->x+initial->width+dx,left+180,1000000.f);
            if(commentResizeEdges_&4)top=edge(initial->y+dy,0.f,bottom-100);
            if(commentResizeEdges_&8)bottom=edge(initial->y+initial->height+dy,top+100,1000000.f);
            frame->x=left;frame->y=top;frame->width=right-left;frame->height=bottom-top;
            nodeDragChanged_=frame->x!=initial->x||frame->y!=initial->y||frame->width!=initial->width||frame->height!=initial->height;
        }
        if(!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if(nodeDragChanged_)PushUndo(nodeDragStartGraph_);
            commentResizeId_=0;nodeDragChanged_=false;
        }
    }
    auto* draw=ImGui::GetWindowDrawList();
    for(const auto& f:graph.GetCommentFrames()) {
        const ImVec2 first(originX+f.x*canvasZoom_,originY+f.y*canvasZoom_),last(first.x+f.width*canvasZoom_,first.y+f.height*canvasZoom_);
        const ImU32 rgb=f.color&0x00ffffffu;
        draw->AddRectFilled(first,last,rgb|IM_COL32(0,0,0,24),6*canvasZoom_);
        draw->AddRectFilled(first,ImVec2(last.x,first.y+30*canvasZoom_),rgb|IM_COL32(0,0,0,170),6*canvasZoom_);
        draw->AddRect(first,last,selected(f.id)?IM_COL32(255,170,55,255):(rgb|IM_COL32(0,0,0,175)),6*canvasZoom_,0,(selected(f.id)?2.f:1.f)*canvasZoom_);
        draw->PushClipRect(first,last,true);
        const auto label=f.title+(f.moveMembers?"  [グループ]":"  [コメント]");
        draw->AddText(ImVec2(first.x+10*canvasZoom_,first.y+6*canvasZoom_),IM_COL32(230,232,237,255),label.c_str());
        float descriptionBottom=f.y+f.height-8;
        for(int id:f.memberNodeIds)if(const auto* node=graph.FindNode(id))descriptionBottom=(std::min)(descriptionBottom,node->y-8);
        const ImVec2 descMin(first.x+10*canvasZoom_,first.y+36*canvasZoom_),descMax(last.x-10*canvasZoom_,originY+descriptionBottom*canvasZoom_);
        if(descMax.y>descMin.y) {
            draw->PushClipRect(descMin,descMax,true);
            draw->AddText(ImGui::GetFont(),ImGui::GetFontSize(),descMin,IM_COL32(185,190,200,255),f.description.c_str(),nullptr,(std::max)(1.f,descMax.x-descMin.x));
            draw->PopClipRect();
        }
        draw->PopClipRect();
    }
    return hoverId!=0 || nodeDragAnchorId_<0 || commentResizeId_!=0;
#else
    (void)graph;(void)originX;(void)originY;(void)canvasHovered;return false;
#endif
}

void VisualScriptEditor::DrawCommentFrameMenu(VisualScriptGraph& graph) {
#ifdef USE_IMGUI
    if(commentContextRequested_){ImGui::OpenPopup("CommentFrameContext");commentContextRequested_=false;}
    if(ImGui::BeginPopup("CommentFrameContext")) {
        auto* frame=graph.FindCommentFrame(commentContextId_);
        if(frame) {
            ImGui::TextUnformatted(frame->title.c_str());ImGui::Separator();
            ImGui::BeginDisabled(executionLocked_);
            if(ImGui::MenuItem("タイトル・説明・色を編集")){EditCommentFrame(graph,frame->id);}
            if(ImGui::MenuItem("所属ノードも移動する",nullptr,frame->moveMembers)){PushUndo(graph);frame->moveMembers=!frame->moveMembers;}
            if(ImGui::MenuItem("選択ノードを追加",nullptr,false,!selectedNodeIds_.empty())) {
                auto ids=frame->memberNodeIds;for(int id:selectedNodeIds_)if(std::find(ids.begin(),ids.end(),id)==ids.end())ids.push_back(id);
                const auto before=graph;
                if(graph.SetGroupMembers(frame->id,ids,status_)){frame->moveMembers=true;PushUndo(before);}
            }
            if(ImGui::MenuItem("選択ノードを所属から解除",nullptr,false,!selectedNodeIds_.empty())) {
                auto ids=frame->memberNodeIds;std::erase_if(ids,[&](int id){return IsNodeSelected(id);});
                if(ids!=frame->memberNodeIds){PushUndo(graph);frame->memberNodeIds=std::move(ids);}
            }
            if(ImGui::MenuItem("内容に合わせる",nullptr,false,!frame->memberNodeIds.empty())) {
                const auto before=graph;FitFrameToGrid(graph,frame->id);if(before.ToJson()!=graph.ToJson())PushUndo(before);
            }
            if(ImGui::MenuItem("グループ内を整頓",nullptr,false,!frame->memberNodeIds.empty())) {
                selectedNodeIds_=frame->memberNodeIds;selectedCommentIds_={frame->id};ArrangeNodes(graph);
            }
            ImGui::Separator();
            if(ImGui::MenuItem("コピー","Ctrl+C")){CopySelectedNodes(graph);}
            if(ImGui::MenuItem("複製","Ctrl+D")){DuplicateSelectedNodes(graph);frame=nullptr;}
            if(frame && ImGui::MenuItem("枠を削除／グループ解除（ノードを残す）")) {
                const int id=frame->id;PushUndo(graph);graph.RemoveCommentFrame(id);PruneSelection(graph);frame=nullptr;
            }
            if(frame && ImGui::MenuItem("グループと中身を削除")) {
                const auto ids=frame->memberNodeIds;const int id=frame->id;PushUndo(graph);
                graph.RemoveCommentFrame(id);for(int member:ids)graph.RemoveNode(member);PruneSelection(graph);
            }
            ImGui::EndDisabled();
        }
        ImGui::EndPopup();
    }
    if(commentEditRequested_){ImGui::OpenPopup("コメント枠を編集###EditCommentFrame");commentEditRequested_=false;}
    ImGui::SetNextWindowSize(ImVec2(540,440),ImGuiCond_FirstUseEver);
    if(ImGui::BeginPopupModal("コメント枠を編集###EditCommentFrame",nullptr,ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::InputText("タイトル###CommentTitle",commentTitle_.data(),commentTitle_.size());
        ImGui::TextUnformatted("説明");
        ImGui::InputTextMultiline("###CommentDescription",commentDescription_.data(),commentDescription_.size(),ImVec2(-1,(std::max)(80.f,ImGui::GetContentRegionAvail().y-110)));
        ImGui::ColorEdit3("枠の色###CommentColor",commentColor_.data());
        ImGui::Checkbox("所属ノードも移動する###CommentMoveMembers",&commentMoveMembers_);
        const bool conflict=commentEditRevision_!=VisualScriptAuthoring::Revision(graph)||!graph.FindCommentFrame(commentEditId_);
        if(conflict)ImGui::TextWrapped("グラフが変更されました。キャンセルして編集を開き直してください。");
        ImGui::BeginDisabled(executionLocked_||conflict);
        if(ImGui::Button("適用###ApplyCommentFrame")) {
            auto edited=graph;auto* frame=edited.FindCommentFrame(commentEditId_);
            frame->title=commentTitle_.data();frame->description=commentDescription_.data();frame->moveMembers=commentMoveMembers_;
            frame->color=ImGui::ColorConvertFloat4ToU32(ImVec4(commentColor_[0],commentColor_[1],commentColor_[2],1));
            if(edited.ToJson()!=graph.ToJson()){PushUndo(graph);graph=std::move(edited);}
            ImGui::CloseCurrentPopup();commentEditId_=0;
        }
        ImGui::EndDisabled();ImGui::SameLine();
        if(ImGui::Button("キャンセル###CancelCommentFrame")||ImGui::IsKeyPressed(ImGuiKey_Escape)){ImGui::CloseCurrentPopup();commentEditId_=0;}
        ImGui::EndPopup();
    }
#else
    (void)graph;
#endif
}

void VisualScriptEditor::ArrangeCommentBlocks(VisualScriptGraph& graph) {
    auto edited=graph;
    struct Block { int frame=0,node=0;float x=0,y=0,width=0,height=0;std::vector<int> members; };
    std::vector<Block> blocks;
    std::unordered_map<int,bool> grouped;
    for(const auto& frame:graph.GetCommentFrames()) {
        float left=frame.x,top=frame.y,right=frame.x+frame.width,bottom=frame.y+frame.height;
        for(int id:frame.memberNodeIds)if(const auto* node=graph.FindNode(id)) {
            grouped[id]=true;left=(std::min)(left,node->x);top=(std::min)(top,node->y);
            right=(std::max)(right,node->x+kNodeWidth);bottom=(std::max)(bottom,node->y+VisualScriptGraph::GetNodeHeight(*node));
        }
        blocks.push_back({frame.id,0,left,top,right-left,bottom-top,frame.memberNodeIds});
    }
    for(const auto& node:graph.GetNodes())if(!grouped.contains(node.id))blocks.push_back({0,node.id,node.x,node.y,kNodeWidth,VisualScriptGraph::GetNodeHeight(node),{node.id}});
    std::stable_sort(blocks.begin(),blocks.end(),[](const auto& a,const auto& b){return a.y!=b.y?a.y<b.y:a.x<b.x;});
    const float origin=gridSnapEnabled_?GridCoordinate(40):40;
    float x=origin,y=origin,rowHeight=0;
    for(const auto& block:blocks) {
        if(x>origin && x+block.width>1800){x=origin;y+=rowHeight+80;if(gridSnapEnabled_)y=std::ceil(y/gridSpacing_)*gridSpacing_;rowHeight=0;}
        const auto frames=block.frame?std::vector<int>{block.frame}:std::vector<int>{};
        float dx=x-block.x,dy=y-block.y;if(gridSnapEnabled_)SnapMoveDelta(edited,frames,block.members,block.node,dx,dy);
        edited.MoveCommentSelection(frames,block.members,dx,dy);
        x+=block.width+80;if(gridSnapEnabled_)x=std::ceil(x/gridSpacing_)*gridSpacing_;rowHeight=(std::max)(rowHeight,block.height);
    }
    const auto errors=VisualScriptAuthoring::Validate(edited,false);
    if(!errors.empty()){status_=errors.front();return;}
    if(edited.ToJson()!=graph.ToJson()){PushUndo(graph);graph=std::move(edited);}
    status_="グループ内部の配置を保ち、枠と単独ノードを整頓しました。";
}

VisualScriptGraph& VisualScriptEditor::ActiveGraph(VisualScriptGraph& root) const {
    auto* graph=root.FindGraph(activeGraphId_);return graph?*graph:root;
}
const VisualScriptGraph& VisualScriptEditor::ActiveGraph(const VisualScriptGraph& root) const {
    const auto* graph=root.FindGraph(activeGraphId_);return graph?*graph:root;
}
void VisualScriptEditor::NavigateGraph(const std::string& id,int node,bool history) {
    pendingGraphId_=id;pendingGraphNode_=node;pendingHistory_=history;
}
void VisualScriptEditor::ApplyGraphNavigation() {
    if(!document_)return;
    if(!document_->FindGraph(activeGraphId_)&&pendingGraphId_.empty())pendingGraphId_="main";
    if(pendingGraphId_.empty())return;
    const auto id=document_->FindGraph(pendingGraphId_)?pendingGraphId_:std::string("main");
    const int node=pendingGraphNode_;pendingGraphId_.clear();pendingGraphNode_=0;
    if(id!=activeGraphId_) {
        graphViews_[activeGraphId_]={canvasZoom_,canvasScrollX_,canvasScrollY_,selectedNodeIds_,selectedCommentIds_};
        if(pendingHistory_)graphHistory_.push_back(activeGraphId_);
        activeGraphId_=id;graphNavigationChanged_=true;
        const auto view=graphViews_[id];canvasZoom_=view.zoom;canvasScrollX_=view.x;canvasScrollY_=view.y;selectedNodeIds_=view.nodes;selectedCommentIds_=view.comments;
        selectedNodeId_=selectedNodeIds_.empty()?0:selectedNodeIds_.back();
        draggingSourceNodeId_=nodeDragAnchorId_=commentResizeId_=0;nodeDragChanged_=false;nodeDragSelection_.clear();nodeDragComments_.clear();
        nodeBodyDragCapture_=marqueeSelecting_=canvasPanning_=false;nodeSearchRequested_=false;commentContextRequested_=false;commentEditRequested_=false;commentEditId_=0;
        keyPickerNodeId_=0;openKeyPickerRequested_=false;pendingFocusNodeId_=0;
    }
    if(node)RequestNodeFocus(ActiveGraph(*document_),node);
}
void VisualScriptEditor::OpenFunctionDialog(bool extract) {
    if(!document_||executionLocked_)return;
    functionNew_=true;functionExtract_=extract;functionDraft_=VisualScriptFunction{};
    functionDraft_.name=extract?"まとめた処理":"新しい関数";
    int suffix=2;
    const auto duplicate=[&](){return std::any_of(document_->GetFunctions().begin(),document_->GetFunctions().end(),[&](const auto& f){return f.name==functionDraft_.name;});};
    while(duplicate())functionDraft_.name=(extract?"まとめた処理":"新しい関数")+std::to_string(suffix++);
    extractionGraph_=activeGraphId_;extractionNodes_=selectedNodeIds_;functionDraftRevision_=document_->ToJson();functionDialogRequested_=true;
}
void VisualScriptEditor::DrawFunctionBar(VisualScriptComponent& component) {
#ifdef USE_IMGUI
    auto& root=component.GetGraph();
    if(extractRequested_){extractRequested_=false;OpenFunctionDialog(true);}
    const auto* active=root.FindFunction(activeGraphId_);
    if(!graphHistory_.empty()) {
        if(ImGui::SmallButton("戻る###BackFunctionGraph")){const auto id=graphHistory_.back();graphHistory_.pop_back();NavigateGraph(id,0,false);}
        ImGui::SameLine();
    }
    ImGui::SetNextItemWidth(270);
    if(ImGui::BeginCombo("グラフ###FunctionGraphSelect",active?active->name.c_str():root.FindBehavior(activeGraphId_)?root.FindBehavior(activeGraphId_)->name.c_str():"イベントグラフ")) {
        if(ImGui::Selectable("イベントグラフ",activeGraphId_=="main"))NavigateGraph("main");
        for(const auto& b:root.GetBehaviors())if(ImGui::Selectable(("目的別処理 / "+b.name+"###"+b.id).c_str(),activeGraphId_==b.id))NavigateGraph(b.id);
        for(const auto& f:root.GetFunctions()) {
            const auto label=(f.subgraph?"サブグラフ / ":f.pure?"計算関数 / ":"実行関数 / ")+f.name+"###"+f.id;
            if(ImGui::Selectable(label.c_str(),activeGraphId_==f.id))NavigateGraph(f.id);
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();ImGui::BeginDisabled(executionLocked_||root.GetFunctions().size()>=128);
    if(ImGui::Button("関数を作成###NewVisualFunction"))OpenFunctionDialog(false);
    ImGui::SameLine();ImGui::BeginDisabled(selectedNodeIds_.empty());
    if(ImGui::Button("選択を関数化###ExtractVisualFunction"))OpenFunctionDialog(true);
    ImGui::EndDisabled();ImGui::EndDisabled();
    if(active) {
        ImGui::SameLine();ImGui::BeginDisabled(executionLocked_);
        if(ImGui::Button("関数の設定###ConfigureVisualFunction")){functionDraft_=*active;functionNew_=functionExtract_=false;functionDraftRevision_=root.ToJson();functionDialogRequested_=true;}
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("使用箇所###FindFunctionUsages"))
            usageFunctionId_ = active->id;
        ImGui::TextWrapped("%s / %s",
                           active->pure       ? "計算関数"
                           : active->subgraph ? "処理セット（待機可）"
                                              : "同期実行関数",
                           active->description.c_str());
        ImGui::TextDisabled("入口から引数を取得し、戻るノードへ結果をつなぎます。変数欄はこの関数のローカル変数です。");
    }
    if(!usageFunctionId_.empty()) {
        const auto* function=root.FindFunction(usageFunctionId_);
        if(function&&ImGui::CollapsingHeader(("使用箇所: "+function->name+"###FunctionUsages").c_str(),ImGuiTreeNodeFlags_DefaultOpen)) {
            int count=0;
            const auto usages=[&](const VisualScriptGraph& graph,const std::string& name) {
                for(const auto& n:graph.GetNodes())if(n.type==VisualScriptNodeType::CallFunction&&n.functionId==usageFunctionId_){++count;
                    if(ImGui::Selectable((name+" / #"+std::to_string(n.id)+"###Use"+graph.GetGraphId()+std::to_string(n.id)).c_str()))NavigateGraph(graph.GetGraphId(),n.id);
                }
            };
            usages(root,"イベントグラフ");for(const auto& f:root.GetFunctions())usages(f.graph,f.name);
            if(!count)ImGui::TextDisabled("まだ呼び出されていません。");
            if(ImGui::SmallButton("使用箇所を閉じる"))usageFunctionId_.clear();
        }
    }
    if(std::any_of(authoringChanges_.begin(),authoringChanges_.end(),[](const auto& c){return c.kind.starts_with("function_");})) {
        if(ImGui::CollapsingHeader("関数の変更内容###FunctionChanges",ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::BeginChild("FunctionChangeList",ImVec2(0,110),true);for(const auto& change:authoringChanges_)ImGui::TextWrapped("%s",change.message.c_str());ImGui::EndChild();
            if(ImGui::SmallButton("変更表示を閉じる###ClearFunctionChanges"))authoringChanges_.clear();
        }
    }
    if(functionDialogRequested_){ImGui::OpenPopup("関数・サブグラフ###VisualFunctionDialog");functionDialogRequested_=false;}
    ImGui::SetNextWindowSize(ImVec2(760,640),ImGuiCond_FirstUseEver);
    if(ImGui::BeginPopupModal("関数・サブグラフ###VisualFunctionDialog",nullptr,ImGuiWindowFlags_NoSavedSettings)) {
        const auto text=[&](const char* label,std::string& value,size_t capacity,bool multiline=false){std::vector<char> buffer(capacity,0);std::copy_n(value.data(),(std::min)(value.size(),buffer.size()-1),buffer.data());const bool changed=multiline?ImGui::InputTextMultiline(label,buffer.data(),buffer.size(),ImVec2(-1,65)):ImGui::InputText(label,buffer.data(),buffer.size());if(changed)value=buffer.data();};
        text("名前###FunctionName",functionDraft_.name,129);
        if(!functionExtract_)text("説明###FunctionDescription",functionDraft_.description,8193,true);
        ImGui::Checkbox("ローカルサブグラフ###FunctionIsSubgraph",&functionDraft_.subgraph);
        if(!functionExtract_)ImGui::Checkbox("計算関数（値だけ・副作用なし）###FunctionPure",&functionDraft_.pure);
        ImGui::TextDisabled("同期関数です。イベント・待機・タイマーはイベントグラフに配置します。");
        if(functionExtract_)ImGui::Text("%d個のノードを移動します。境界の接続から引数・戻り値を作成します。",static_cast<int>(extractionNodes_.size()));
        else if(ImGui::BeginChild("FunctionPorts",ImVec2(0,(std::max)(140.f,ImGui::GetContentRegionAvail().y-100)),true)) {
            for(bool input:{true,false}) {
                auto& ports=input?functionDraft_.inputs:functionDraft_.outputs;ImGui::PushID(input?"inputs":"outputs");
                ImGui::TextUnformatted(input?"入力引数":"戻り値");ImGui::SameLine();ImGui::BeginDisabled(ports.size()>=16);
                if(ImGui::SmallButton("＋追加")){VisualScriptFunctionPort p;p.id="pin-"+VisualScriptParameters::NewId();p.name=(input?"引数":"結果")+std::to_string(ports.size()+1);ports.push_back(p);}
                ImGui::EndDisabled();int remove=-1,up=-1,down=-1;
                for(int i=0;i<static_cast<int>(ports.size());++i) {
                    auto& p=ports[i];ImGui::PushID(p.id.c_str());ImGui::SetNextItemWidth(150);text("###PortName",p.name,129);ImGui::SameLine();
                    int type=static_cast<int>(p.type)-1;const char* names[]={"Boolean","Float","Vector3","GameObject"};ImGui::SetNextItemWidth(115);
                    if(ImGui::Combo("###PortType",&type,names,4))p.type=static_cast<VisualScriptValueType>(type+1);
                    ImGui::SameLine();if(ImGui::SmallButton("↑"))up=i;ImGui::SameLine();if(ImGui::SmallButton("↓"))down=i;ImGui::SameLine();if(ImGui::SmallButton("削除"))remove=i;
                    ImGui::SetNextItemWidth(260);
                    if(p.type==VisualScriptValueType::Boolean)ImGui::Checkbox("既定値###PortDefault",&p.boolValue);
                    else if(p.type==VisualScriptValueType::Float)ImGui::DragFloat("既定値###PortDefault",&p.floatValue,.1f);
                    else if(p.type==VisualScriptValueType::Vector3)ImGui::DragFloat3("既定値###PortDefault",&p.vectorValue.x,.1f);
                    else ImGui::TextDisabled("未接続時は空のGameObjectです。");
                    ImGui::TextDisabled("ID: %s",p.id.c_str());ImGui::Separator();ImGui::PopID();
                }
                if(remove>=0)ports.erase(ports.begin()+remove);else if(up>0)std::swap(ports[up],ports[up-1]);else if(down>=0&&down+1<static_cast<int>(ports.size()))std::swap(ports[down],ports[down+1]);
                ImGui::PopID();
            }
        }
        if(!functionExtract_)ImGui::EndChild();
        ImGui::BeginDisabled(executionLocked_);
        if(ImGui::Button("適用###ApplyVisualFunction")) {
            if(root.ToJson()!=functionDraftRevision_)status_="編集中にスクリプトが変更されました。開き直してください。";
            else {
                auto edited=root;std::string id;
                if(functionExtract_) {
                    if(!edited.ExtractFunction(extractionGraph_,extractionNodes_,functionDraft_.name,functionDraft_.subgraph,id,status_))id.clear();
                } else {
                    if(functionNew_){auto& f=edited.AddFunction(functionDraft_.name,functionDraft_.pure,functionDraft_.subgraph);id=f.id;f.description=functionDraft_.description;f.inputs=functionDraft_.inputs;f.outputs=functionDraft_.outputs;}
                    else{auto* f=edited.FindFunction(functionDraft_.id);if(f){*f=functionDraft_;id=f->id;}}
                    edited.RefreshFunctionSignatures();
                    const auto issues=VisualScriptAuthoring::Validate(edited,false);if(!issues.empty()){status_=issues.front();id.clear();}
                }
                if(!id.empty()){auto changes=VisualScriptAuthoring::Diff(root,edited);PushUndo(root);root=std::move(edited);authoringChanges_=std::move(changes);NavigateGraph(id);ImGui::CloseCurrentPopup();status_="関数を反映しました。Ctrl+Zでまとめて戻せます。";}
            }
        }
        ImGui::EndDisabled();ImGui::SameLine();
        if(ImGui::Button("キャンセル###CancelVisualFunction")||ImGui::IsKeyPressed(ImGuiKey_Escape))ImGui::CloseCurrentPopup();
        if(!functionNew_&&!functionExtract_) {
            int uses=0;const auto count=[&](const VisualScriptGraph& g){for(const auto& n:g.GetNodes())if(n.type==VisualScriptNodeType::CallFunction&&n.functionId==functionDraft_.id)++uses;};count(root);for(const auto& f:root.GetFunctions())count(f.graph);
            ImGui::SameLine();ImGui::BeginDisabled(executionLocked_||uses>0);
            if(ImGui::Button("関数を削除###RemoveVisualFunction")){PushUndo(root);root.RemoveFunction(functionDraft_.id);NavigateGraph("main");ImGui::CloseCurrentPopup();}
            ImGui::EndDisabled();if(uses)ImGui::TextDisabled("使用中: %d箇所。使用箇所の呼び出しを外すと削除できます。",uses);
        }
        if(!status_.empty())ImGui::TextWrapped("%s",status_.c_str());
        ImGui::EndPopup();
    }
#else
    (void)component;
#endif
}
VisualScriptNode VisualScriptEditor::CandidateNode(const VisualScriptGraph::NodeCandidate& candidate) const {
    VisualScriptGraph graph;
    if(!candidate.functionId.empty()&&document_)if(const auto* f=document_->FindFunction(candidate.functionId))return graph.AddFunctionCall(*f);
    auto node=graph.AddNode(candidate.type);
    if(candidate.type==VisualScriptNodeType::FunctionReturn&&document_)if(const auto* f=document_->FindFunction(activeGraphId_)) {
        node.functionId=f->id;node.functionPure=f->pure;node.functionInputs=f->inputs;node.functionOutputs=f->outputs;
    }
    return node;
}
std::vector<VisualScriptGraph::NodeCandidate> VisualScriptEditor::SearchFunctions(const VisualScriptGraph& graph,const std::string& query) {
    using N=VisualScriptNodeType;using D=VisualScriptGraph::PinDirection;
    auto candidates=nodeSearchSourceId_?graph.GetConnectionCandidates(query,{nodeSearchSourceId_,nodeSearchSourcePin_,nodeSearchSourceIsInput_?D::Input:D::Output,{}}):VisualScriptGraph::SearchNodeCatalog(query);
    const auto* owner=document_?document_->FindFunction(activeGraphId_):nullptr;
    std::erase_if(candidates,[&](const auto& c){
        if(c.type==N::CallFunction||c.type==N::FunctionEntry||c.type==N::FunctionReturn)return true;
        if (owner) {
            const std::string type = VisualScriptGraph::GetNodeTypeName(c.type);
            if (type.starts_with("Event") ||
                (c.type == N::Delay && (!owner->subgraph || owner->pure)) ||
                c.type == N::StartTimer || c.type == N::StopTimer)
                return true;
            if(owner->pure){if(c.type==N::RandomFloat||c.type==N::RandomInteger)return true;for(const auto& p:VisualScriptGraph::GetInputPins(c.type))if(p.type==VisualScriptValueType::Execution)return true;for(const auto& p:VisualScriptGraph::GetOutputPins(c.type))if(p.type==VisualScriptValueType::Execution)return true;}
        }
        return false;
    });
    const auto lower=[](std::string value){for(auto& c:value)if(static_cast<unsigned char>(c)<128)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return value;};
    const auto matches=[&](const std::string& text){std::istringstream words(lower(query));std::string word;const auto haystack=lower(text);while(words>>word)if(haystack.find(word)==std::string::npos)return false;return true;};
    const auto append=[&](VisualScriptGraph::NodeCandidate c) {
        const auto node=CandidateNode(c);
        if(!nodeSearchSourceId_){c.pinIndex=-1;candidates.push_back(c);return;}
        const auto pins=nodeSearchSourceIsInput_?VisualScriptGraph::GetOutputPins(node):VisualScriptGraph::GetInputPins(node);
        for(int i=0;i<static_cast<int>(pins.size());++i) {
            const auto check=graph.CanConnect({nodeSearchSourceId_,nodeSearchSourcePin_,nodeSearchSourceIsInput_?D::Input:D::Output,{}},{0,i,nodeSearchSourceIsInput_?D::Output:D::Input,c.type,&node});
            if(check.allowed){c.pinIndex=i;c.replacesExisting=check.ReplacesExisting();candidates.push_back(c);}
        }
    };
    if(owner&&!owner->pure&&matches("関数から戻る return 戻り値"))append({N::FunctionReturn,-1,0,false,{}});
    if(document_)for(const auto& f:document_->GetFunctions()) {
        if(owner&&owner->pure&&!f.pure)continue;
        if(!matches(f.name+" "+f.description+" "+f.id+" function 関数 サブグラフ"))continue;
        std::set<std::string> visited;
        std::function<bool(const std::string&)> reaches=[&](const std::string& id){if(id==activeGraphId_)return true;if(!visited.insert(id).second)return false;if(const auto* fn=document_->FindFunction(id))for(const auto& node:fn->graph.GetNodes())if(node.type==N::CallFunction&&reaches(node.functionId))return true;return false;};
        if(owner&&reaches(f.id))continue;
        append({N::CallFunction,-1,0,false,f.id});
    }
    return candidates;
}

bool VisualScriptEditor::ShowPin(const VisualScriptGraph& graph, const VisualScriptNode& node,
                                 int index, bool input) const {
    const auto pins =
        input ? VisualScriptGraph::GetInputPins(node) : VisualScriptGraph::GetOutputPins(node);
    if (index < 0 || index >= static_cast<int>(pins.size()))
        return false;
    if (editMode_ != EditMode::Simple || showValuePins_ || expandedPins_.contains(node.id) ||
        pins[index].type == VisualScriptValueType::Execution)
        return true;
    if (input)
        return graph.FindInputLink(node.id, index) != nullptr;
    for (const auto& p : VisualScriptGraph::GetInputPins(node))
        if (p.type == VisualScriptValueType::Execution) {
            for (const auto& l : graph.GetLinks())
                if (l.sourceNodeId == node.id && l.sourcePinIndex == index)
                    return true;
            return false;
        }
    return true;
}
void VisualScriptEditor::DrawLearningBar(VisualScriptComponent& component) {
#ifdef USE_IMGUI
    int mode = static_cast<int>(editMode_);
    ImGui::SetNextItemWidth(240);
    if (ImGui::Combo("表示###VisualExperienceMode", &mode, "かんたん\0標準\0詳細\0"))
        editMode_ = static_cast<EditMode>(mode);
    if (editMode_ == EditMode::Simple) {
        ImGui::SameLine();
        ImGui::Checkbox("値のピンも表示###ShowVisualValuePins", &showValuePins_);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(executionLocked_);
    if (ImGui::Button("処理セットを追加###AddVisualRecipe"))
        ImGui::OpenPopup("VisualRecipeMenu");
    if (ImGui::BeginPopup("VisualRecipeMenu")) {
        auto* object = component.GetOwner();
        auto* renderer = object ? object->GetComponent<ModelRendererComponent>() : nullptr;
        if (renderer && renderer->GetModel()) {
            ImGui::TextUnformatted("このオブジェクトの材質を操作します");
            if (ImGui::BeginCombo("変更する部分", std::to_string(recipeSlot_ + 1).c_str())) {
                for (uint32_t i = 0; i < renderer->GetModel()->GetMaterialCount(); ++i) {
                    const auto* m = renderer->GetModel()->GetMaterial(i);
                    const auto label =
                        (m && !m->name.empty() ? m->name : "材質 " + std::to_string(i + 1)) + "##" +
                        std::to_string(i);
                    if (ImGui::Selectable(label.c_str(), i == recipeSlot_)) {
                        recipeSlot_ = i;
                        recipeField_.clear();
                    }
                }
                ImGui::EndCombo();
            }
            auto material = renderer->GetShaderMaterial(recipeSlot_);
            std::string label = "最初の公開色";
            if (material)
                for (const auto& p : material->GetParameterDefinitions())
                    if (p.id == recipeField_)
                        label = p.ui.displayName.empty() ? p.name : p.ui.displayName;
            if (ImGui::BeginCombo("変更する色", label.c_str())) {
                if (material)
                    for (const auto& p : material->GetParameterDefinitions())
                        if (p.type == ShaderParameterType::Float4 &&
                            (p.color || p.ui.category == "色") && p.ui.exposed) {
                            if (ImGui::Selectable(
                                    (p.ui.displayName.empty() ? p.name : p.ui.displayName).c_str(),
                                    p.id == recipeField_))
                                recipeField_ = p.id.empty() ? p.name : p.id;
                        }
                ImGui::EndCombo();
            }
            ImGui::Separator();
        }
        if (ImGui::MenuItem("赤く点滅して元の色へ戻す"))
            AddRecipe(component, 0);
        if (ImGui::MenuItem("色を変える"))
            AddRecipe(component, 1);
        if (ImGui::MenuItem("色の明るさを取り出す"))
            AddRecipe(component, 2);
        ImGui::EndPopup();
    }
    ImGui::EndDisabled();
    if (repairSource_ && repairGraphId_ != activeGraphId_)
        repairSource_ = repairTarget_ = 0;
    if (repairSource_) {
        ImGui::BeginDisabled(executionLocked_);
        if (ImGui::Button("色の明るさを取り出して接続###RepairVisualColor")) {
            auto& graph = ActiveGraph(component.GetGraph());
            const auto before = graph;
            if (MaterialNodes::ConnectBrightness(graph, repairSource_, 0, repairTarget_,
                                                 repairInput_, status_)) {
                PushUndo(before);
                status_ = "明るさへの変換を追加して接続しました。1回のUndoで戻せます。";
            }
            repairSource_ = repairTarget_ = 0;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::SmallButton("取り消し###CancelVisualRepair"))
            repairSource_ = repairTarget_ = 0;
    }
    if (editMode_ == EditMode::Simple)
        ImGui::TextDisabled(
            "白い線は処理の順番、色付きの線は値。値をつなぐ場合は「値のピンも表示」。");
    ImGui::BeginChild("VisualNodeLearningHelp", ImVec2(0, 96), true);
    if (const auto* n = ActiveGraph(component.GetGraph()).FindNode(selectedNodeId_)) {
        if (const auto* info = VisualScriptGraph::FindNodeCatalogEntry(n->type)) {
            ImGui::TextWrapped("%s", info->description);
            if (editMode_ == EditMode::Detailed)
                ImGui::TextDisabled("%s / #%d", VisualScriptGraph::GetNodeTypeName(n->type), n->id);
        }
        if (n->type == VisualScriptNodeType::CallFunction &&
            ImGui::SmallButton("選択した処理セットの中を開く###OpenVisualRecipe"))
            NavigateGraph(n->functionId);
    } else
        ImGui::TextDisabled(
            "ノードを選ぶと、ここに使い方を表示します。右クリック／Tabで追加できます。");
    ImGui::EndChild();
#else
    (void)component;
#endif
}

void VisualScriptEditor::AddRecipe(VisualScriptComponent& component, int recipe) {
    if (executionLocked_)
        return;
    auto& root = component.GetGraph();
    const auto before = root;
    std::string field, label = "色";
    uint32_t slot = recipeSlot_;
    if (recipe < 2) {
        auto* object = component.GetOwner();
        auto* renderer = object ? object->GetComponent<ModelRendererComponent>() : nullptr;
        auto material = renderer ? renderer->GetShaderMaterial(slot) : nullptr;
        if (!material) {
            status_ =
                "先にオブジェクトへ材質を割り当ててください。処理セットには公開された色の項目が必要です。";
            return;
        }
        for (const auto& p : material->GetParameterDefinitions())
            if (p.type == ShaderParameterType::Float4 && (p.color || p.ui.category == "色") &&
                p.ui.exposed) {
                if (field.empty() || p.id == recipeField_ || p.name == recipeField_) {
                    field = p.id.empty() ? p.name : p.id;
                    label = p.ui.displayName.empty() ? p.name : p.ui.displayName;
                }
                if (p.id == recipeField_ || p.name == recipeField_)
                    break;
            }
        if (field.empty()) {
            status_ =
                "材質に公開された色の項目がありません。シェーダーグラフの公開設定を確認してください。";
            return;
        }
    }
    int call = 0;
    if (!root.AddProcessSet(recipe, field, label, slot, activeGraphId_, call, status_))
        return;
    PushUndo(before);
    SelectNode(call);
    RequestNodeFocus(ActiveGraph(root), call);
    status_ =
        "処理セットを追加しました。見出しをダブルクリックすると中を編集できます。1回のUndoで戻せます。";
}

