#include "ShaderGraphEditor.h"
#include <algorithm>
#include <array>
#include <cstring>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include <Windows.h>
#include <commdlg.h>
namespace {
std::string ChooseFile(bool include) {
    std::array<wchar_t, 32768> buffer{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.lpstrFilter =
        include
            ? L"HLSL include (*.hlsli;*.hlsl)\0*.hlsli;*.hlsl\0\0"
            : L"Shader subgraph (*.shadersubgraph.json;*.shadergraph.json)\0*.shadersubgraph.json;*.shadergraph.json\0\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&dialog))
        return {};
    std::error_code ec;
    auto path = std::filesystem::relative(buffer.data(), std::filesystem::current_path(), ec);
    auto s = (ec ? std::filesystem::path(buffer.data()) : path).generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
} // namespace
#endif
void ShaderGraphEditor::DrawFunctionInspector(Node& n) {
#ifdef USE_IMGUI
    using T = NodeType;
    using V = ValueType;
    if (n.type != T::CustomHLSL && n.type != T::Subgraph && n.type != T::FunctionInput &&
        n.type != T::FunctionOutput)
        return;
    const char* types[]{"Float", "Vector2", "Vector3", "Vector4", "Texture2D"};
    const char* spaces[]{"汎用", "ローカル", "ワールド", "接線空間"};
    auto before = Capture();
    const auto finish = [&]() {
        if (ImGui::IsItemActivated()) {
            editBefore_ = before;
            editing_ = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit())
            EndEdit();
    };
    const auto text = [&](const char* label, std::string& value, size_t capacity) {
        std::vector<char> buffer(capacity);
        std::copy_n(value.data(), (std::min)(value.size(), buffer.size() - 1), buffer.data());
        before = Capture();
        if (ImGui::InputText(label, buffer.data(), buffer.size()))
            value = buffer.data();
        finish();
    };
    if (n.type == T::Subgraph) {
        text("サブグラフのパス", n.subgraphPath, 1025);
        std::string selected;
        if (ImGui::Button("ファイルを選択###ChooseSubgraph"))
            selected = ChooseFile(false);
        ImGui::SameLine();
        const bool refresh = ImGui::Button("入出力を更新");
        if (!selected.empty() || refresh) {
            std::string error;
            const auto path = selected.empty() ? n.subgraphPath : selected;
            const auto* first = reinterpret_cast<const char8_t*>(path.data());
            if (!SetSubgraph(n.id, std::filesystem::path(std::u8string(first, first + path.size())),
                             error))
                status_ = error;
            else
                status_ = "関数の入出力を読み込みました。";
        }
        ImGui::Text("戻り値: %s / 入力 %zu", types[static_cast<int>(n.resultType)],
                    n.functionInputs.size());
        for (const auto& p : n.functionOutputs)
            ImGui::BulletText("%s: %s", p.label.c_str(), types[static_cast<int>(p.type)]);
        if (ImGui::Button("呼び出し先を開く")) {
            linkPath_ = std::filesystem::path(std::u8string(
                reinterpret_cast<const char8_t*>(n.subgraphPath.data()), n.subgraphPath.size()));
            openLinkRequested_ = true;
        }
        ImGui::TextWrapped(
            "未保存の編集とUndoを保持して開きます。「呼び出し元へ戻る」で戻れます。保存後、呼び出し元で再適用します。");
        return;
    }
    int result = static_cast<int>(n.resultType), space = static_cast<int>(n.resultSpace);
    before = Capture();
    if (ImGui::Combo(n.type == T::FunctionInput ? "入力の型" : "戻り値の型", &result, types,
                     n.type == T::FunctionInput ? 5 : 4)) {
        n.resultType = static_cast<V>(result);
        Record(before);
    }
    before = Capture();
    if (ImGui::Combo("座標空間", &space, spaces, 4)) {
        n.resultSpace = static_cast<Space>(space);
        Record(before);
    }
    if (n.type == T::FunctionInput) {
        before = Capture();
        if (n.resultType == V::Float)
            ImGui::DragFloat("入力の既定値", n.value.data(), .01f);
        else if (n.resultType == V::Vector2)
            ImGui::DragFloat2("入力の既定値", n.value.data(), .01f);
        else if (n.resultType == V::Vector3)
            ImGui::DragFloat3("入力の既定値", n.value.data(), .01f);
        else if (n.resultType == V::Vector4)
            ImGui::DragFloat4("入力の既定値", n.value.data(), .01f);
        else
            ImGui::TextDisabled("呼び出し元で画像を接続します。");
        finish();
        return;
    }
    if (n.type == T::FunctionOutput)
        return;
    for (size_t i = 0; i < n.functionInputs.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        auto& p = n.functionInputs[i];
        auto old = p.name;
        text("引数名", p.name, 65);
        if (old != p.name) {
            auto link = n.connections.extract(old);
            if (!link.empty()) {
                link.key() = p.name;
                n.connections.insert(std::move(link));
            }
        }
        text("表示名", p.label, 256);
        int type = static_cast<int>(p.type);
        before = Capture();
        if (ImGui::Combo("型", &type, types, 5)) {
            p.type = static_cast<V>(type);
            Record(before);
        }
        int inputSpace = static_cast<int>(p.space);
        before = Capture();
        if (ImGui::Combo("入力の空間", &inputSpace, spaces, 4)) {
            p.space = static_cast<Space>(inputSpace);
            Record(before);
        }
        before = Capture();
        if (p.type == V::Float)
            ImGui::DragFloat("既定値", p.value.data(), .01f);
        else if (p.type == V::Vector2)
            ImGui::DragFloat2("既定値", p.value.data(), .01f);
        else if (p.type == V::Vector3)
            ImGui::DragFloat3("既定値", p.value.data(), .01f);
        else if (p.type == V::Vector4)
            ImGui::DragFloat4("既定値", p.value.data(), .01f);
        else
            ImGui::TextDisabled("画像の接続が必要です。");
        finish();
        ImGui::Separator();
        ImGui::PopID();
    }
    if (n.functionInputs.size() < 8 && ImGui::Button("入力を追加")) {
        before = Capture();
        std::string name = "Input" + std::to_string(n.functionInputs.size());
        while (std::any_of(n.functionInputs.begin(), n.functionInputs.end(),
                           [&](const auto& p) { return p.name == name; }))
            name += "_";
        n.functionInputs.push_back({name, name, V::Vector4});
        Record(before);
    }
    if (!n.functionInputs.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("末尾の入力を削除")) {
            before = Capture();
            n.connections.erase(n.functionInputs.back().name);
            n.functionInputs.pop_back();
            Record(before);
        }
    }
    text("includeファイル（任意）", n.includePath, 1025);
    if (ImGui::Button("includeを選択")) {
        auto path = ChooseFile(true);
        if (!path.empty()) {
            before = Capture();
            n.includePath = path;
            Record(before);
        }
    }
    if (ImGui::Button("コード編集を開く")) {
        SetEditMode(EditMode::Advanced);
        advancedTab_ = 1;
        selectAdvancedTab_ = true;
    }
    ImGui::TextWrapped(
        "色分け・行番号・Ctrl+Spaceの補完を使って編集できます。入力名を変数として使い、returnで結果を返します。");

#else
    (void)n;
#endif
}
