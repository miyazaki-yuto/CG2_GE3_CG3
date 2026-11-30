#include "EditorCommands.h"

#include "VisualScriptJson.h"
// ショートカットはエディター（ImGui）専用。Release（USE_IMGUIなし）ではImGuiを一切使わない。
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <utility>

namespace EditorCommands {
namespace {

std::vector<std::pair<int, std::string>> BuildKeyNames() {
    std::vector<std::pair<int, std::string>> names;
    for (int i = 0; i < 26; ++i)
        names.emplace_back(ImGuiKey_A + i, std::string(1, static_cast<char>('A' + i)));
    for (int i = 0; i < 10; ++i)
        names.emplace_back(ImGuiKey_0 + i, std::string(1, static_cast<char>('0' + i)));
    for (int i = 0; i < 12; ++i)
        names.emplace_back(ImGuiKey_F1 + i, "F" + std::to_string(i + 1));
    const std::pair<int, const char*> others[] = {
        {ImGuiKey_Delete, "Delete"},     {ImGuiKey_Insert, "Insert"},
        {ImGuiKey_Home, "Home"},         {ImGuiKey_End, "End"},
        {ImGuiKey_PageUp, "PageUp"},     {ImGuiKey_PageDown, "PageDown"},
        {ImGuiKey_UpArrow, "Up"},        {ImGuiKey_DownArrow, "Down"},
        {ImGuiKey_LeftArrow, "Left"},    {ImGuiKey_RightArrow, "Right"},
        {ImGuiKey_Space, "Space"},       {ImGuiKey_Backspace, "Backspace"},
        {ImGuiKey_Minus, "-"},           {ImGuiKey_Equal, "="},
        {ImGuiKey_Comma, ","},           {ImGuiKey_Period, "."},
        {ImGuiKey_Slash, "/"},           {ImGuiKey_Semicolon, ";"},
    };
    for (const auto& [key, name] : others)
        names.emplace_back(key, name);
    return names;
}

const std::vector<std::pair<int, std::string>>& KeyNames() {
    static const auto names = BuildKeyNames();
    return names;
}

std::u32string Decode(const std::string& text) {
    std::u32string out;
    for (size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);
        const int extra = lead < 0x80 ? 0 : (lead >> 5) == 6 ? 1 : (lead >> 4) == 14 ? 2 : (lead >> 3) == 30 ? 3 : 0;
        char32_t value = extra == 0 ? lead : lead & (0x3Fu >> extra);
        for (int j = 1; j <= extra && i + j < text.size(); ++j)
            value = (value << 6) | (static_cast<unsigned char>(text[i + j]) & 0x3Fu);
        if (value < 0x80)
            value = static_cast<char32_t>(std::tolower(static_cast<int>(value)));
        out.push_back(value);
        i += static_cast<size_t>(extra) + 1;
    }
    return out;
}

KeyChord Key(int key, bool ctrl = false, bool shift = false, bool alt = false) {
    return {key, ctrl, shift, alt};
}

} // namespace

std::string ChordToText(const KeyChord& chord) {
    std::string text;
    if (chord.ctrl)
        text += "Ctrl+";
    if (chord.shift)
        text += "Shift+";
    if (chord.alt)
        text += "Alt+";
    for (const auto& [key, name] : KeyNames())
        if (key == chord.key)
            return text + name;
    return text + "?";
}

bool ParseChord(const std::string& text, KeyChord& chord) {
    KeyChord result;
    std::string rest = text;
    const auto consume = [&rest](const char* prefix) {
        const std::string value = prefix;
        if (!rest.starts_with(value) || rest.size() == value.size())
            return false;
        rest.erase(0, value.size());
        return true;
    };
    for (bool found = true; found;) {
        found = false;
        if (consume("Ctrl+"))
            found = result.ctrl = true;
        if (consume("Shift+"))
            found = result.shift = true;
        if (consume("Alt+"))
            found = result.alt = true;
    }
    for (const auto& [key, name] : KeyNames())
        if (name == rest) {
            result.key = key;
            chord = result;
            return true;
        }
    return false;
}

const char* ScopeName(Scope scope) {
    switch (scope) {
    case Scope::Global: return "全体";
    case Scope::Scene: return "シーンビュー";
    case Scope::Hierarchy: return "ヒエラルキー";
    case Scope::Composition: return "ゲーム構成";
    case Scope::VisualScript: return "ビジュアルスクリプト";
    case Scope::ShaderGraph: return "シェーダーグラフ";
    case Scope::Material: return "材質";
    case Scope::UIEditor: return "UI編集";
    }
    return "";
}

const std::vector<int>& BindableKeys() {
    static const std::vector<int> keys = [] {
        std::vector<int> values;
        for (const auto& [key, name] : KeyNames())
            values.push_back(key);
        return values;
    }();
    return keys;
}

int MatchScore(const std::string& query, const std::string& text) {
    const auto q = Decode(query), t = Decode(text);
    if (q.empty())
        return 1;
    if (t.empty())
        return 0;
    const auto at = t.find(q);
    if (at == 0)
        return 4000 - static_cast<int>((std::min)(t.size(), size_t{999}));
    if (at != std::u32string::npos) {
        const char32_t before = t[at - 1];
        const bool word = before == U' ' || before == U'.' || before == U'/' || before == U'-';
        return (word ? 3000 : 2000) - static_cast<int>((std::min)(at, size_t{999}));
    }
    size_t position = 0, first = std::u32string::npos, last = 0;
    for (const char32_t c : q) {
        position = t.find(c, position);
        if (position == std::u32string::npos)
            return 0;
        if (first == std::u32string::npos)
            first = position;
        last = position++;
    }
    return 1000 - static_cast<int>((std::min)(last - first, size_t{999}));
}

Registry::Registry() {
    const auto add = [this](const char* id, const char* label, const char* category, Scope scope,
                            std::vector<KeyChord> keys, const char* keywords = "",
                            bool whileTyping = false, bool repeat = false) {
        Command command;
        command.id = id;
        command.label = label;
        command.category = category;
        command.keywords = keywords;
        command.scope = scope;
        command.defaults = std::move(keys);
        command.whileTyping = whileTyping;
        command.repeat = repeat;
        Add(std::move(command));
    };
    add("edit.undo", "元に戻す", "編集", Scope::Global, {Key(ImGuiKey_Z, true)}, "undo", false, true);
    add("edit.redo", "やり直す", "編集", Scope::Global,
        {Key(ImGuiKey_Y, true), Key(ImGuiKey_Z, true, true)}, "redo", false, true);
    add("file.save", "保存", "ファイル", Scope::Global, {Key(ImGuiKey_S, true)}, "save", true);
    add("file.open", "シーンを読み込む", "ファイル", Scope::Global, {Key(ImGuiKey_O, true)}, "open load", true);
    add("palette.open", "コマンドパレットを開く", "ツール", Scope::Global,
        {Key(ImGuiKey_P, true), Key(ImGuiKey_P, true, true)}, "command palette");
    add("view.keybindings", "キー設定を開く", "ツール", Scope::Global, {}, "keyboard shortcut keybindings");
    add("play.toggle", "再生／停止", "プレイモード", Scope::Global, {}, "play stop run");
    add("layout.reset", "標準レイアウトに戻す", "レイアウト", Scope::Global, {}, "reset layout dock");

    add("panel.scene", "シーンビューへ移動", "パネル", Scope::Global, {}, "focus scene view");
    add("panel.game", "ゲームビューへ移動", "パネル", Scope::Global, {}, "focus game view");
    add("panel.hierarchy", "ヒエラルキーへ移動", "パネル", Scope::Global, {}, "focus hierarchy");
    add("panel.inspector", "インスペクターへ移動", "パネル", Scope::Global, {}, "focus inspector");
    add("panel.assets", "アセットへ移動", "パネル", Scope::Global, {}, "focus assets browser");
    add("panel.problems", "問題へ移動", "パネル", Scope::Global, {}, "focus problems list errors warnings");
    add("panel.visualScript", "ビジュアルスクリプトへ移動", "パネル", Scope::Global, {}, "focus visual script");
    add("panel.shaderGraph", "シェーダーグラフへ移動", "パネル", Scope::Global, {}, "focus shader graph");

    add("gizmo.translate", "移動ツール", "シーンビュー", Scope::Scene, {}, "move translate gizmo");
    add("gizmo.rotate", "回転ツール", "シーンビュー", Scope::Scene, {}, "rotate gizmo");
    add("gizmo.scale", "拡縮ツール", "シーンビュー", Scope::Scene, {}, "scale gizmo");
    add("gizmo.toggleSpace", "グローバル／ローカルを切り替え", "シーンビュー", Scope::Scene, {}, "space local global");
    add("view.toggleGizmos", "ギズモの表示を切り替え", "シーンビュー", Scope::Scene, {}, "gizmo visible");
    add("view.toggleGrid", "グリッドの表示を切り替え", "シーンビュー", Scope::Scene, {}, "grid visible");

    add("hierarchy.rename", "名前を変更", "ヒエラルキー", Scope::Hierarchy, {Key(ImGuiKey_F2)}, "rename");
    add("hierarchy.duplicate", "複製", "ヒエラルキー", Scope::Hierarchy, {Key(ImGuiKey_D, true)}, "duplicate");
    add("hierarchy.delete", "削除", "ヒエラルキー", Scope::Hierarchy, {Key(ImGuiKey_Delete)}, "delete remove");
    add("hierarchy.moveUp", "上へ移動", "ヒエラルキー", Scope::Hierarchy, {Key(ImGuiKey_UpArrow, false, false, true)}, "move up");
    add("hierarchy.moveDown", "下へ移動", "ヒエラルキー", Scope::Hierarchy, {Key(ImGuiKey_DownArrow, false, false, true)}, "move down");

    add("vs.breakpoint", "ブレークポイントの切り替え", "ビジュアルスクリプト", Scope::VisualScript, {Key(ImGuiKey_F9)}, "breakpoint debug");
    add("vs.delete", "選択を削除", "ビジュアルスクリプト", Scope::VisualScript, {Key(ImGuiKey_Delete)}, "delete node");
    add("vs.selectAll", "すべて選択", "ビジュアルスクリプト", Scope::VisualScript, {Key(ImGuiKey_A, true)}, "select all");
    add("vs.copy", "コピー", "ビジュアルスクリプト", Scope::VisualScript, {Key(ImGuiKey_C, true)}, "copy");
    add("vs.cut", "切り取り", "ビジュアルスクリプト", Scope::VisualScript, {Key(ImGuiKey_X, true)}, "cut");
    add("vs.paste", "貼り付け", "ビジュアルスクリプト", Scope::VisualScript, {Key(ImGuiKey_V, true)}, "paste");
    add("vs.duplicate", "複製", "ビジュアルスクリプト", Scope::VisualScript, {Key(ImGuiKey_D, true)}, "duplicate");
    add("vs.group", "コメント枠で囲む", "ビジュアルスクリプト", Scope::VisualScript, {Key(ImGuiKey_G, true)}, "comment group frame");
    add("vs.arrange", "選択を整列", "ビジュアルスクリプト", Scope::VisualScript, {Key(ImGuiKey_L, true)}, "arrange layout");

    add("sg.delete", "選択を削除", "シェーダーグラフ", Scope::ShaderGraph, {Key(ImGuiKey_Delete)}, "delete node");
    add("sg.selectAll", "すべて選択", "シェーダーグラフ", Scope::ShaderGraph, {Key(ImGuiKey_A, true)}, "select all");
    add("sg.copy", "コピー", "シェーダーグラフ", Scope::ShaderGraph, {Key(ImGuiKey_C, true)}, "copy");
    add("sg.paste", "貼り付け", "シェーダーグラフ", Scope::ShaderGraph, {Key(ImGuiKey_V, true)}, "paste");
    add("sg.duplicate", "複製", "シェーダーグラフ", Scope::ShaderGraph, {Key(ImGuiKey_D, true)}, "duplicate");
    add("sg.group", "コメント枠で囲む", "シェーダーグラフ", Scope::ShaderGraph, {Key(ImGuiKey_G, true)}, "comment group frame");
    add("sg.frame", "全体を表示", "シェーダーグラフ", Scope::ShaderGraph, {Key(ImGuiKey_F)}, "frame fit");

    add("ui.delete", "選択を削除", "UI編集", Scope::UIEditor, {Key(ImGuiKey_Delete)}, "delete");
    add("ui.duplicate", "複製", "UI編集", Scope::UIEditor, {Key(ImGuiKey_D, true)}, "duplicate");
    ApplyGizmoDefaults();
}

void Registry::Add(Command command) {
    command.keys = command.defaults;
    commands_.push_back(std::move(command));
}

const Command* Registry::Find(const std::string& id) const {
    const auto it = std::find_if(commands_.begin(), commands_.end(),
                                 [&id](const Command& command) { return command.id == id; });
    return it == commands_.end() ? nullptr : &*it;
}

Command* Registry::FindMutable(const std::string& id) {
    return const_cast<Command*>(Find(id));
}

const Command* Registry::Resolve(const KeyChord& chord, const std::vector<Scope>& scopes) const {
    for (const Scope scope : scopes)
        for (const Command& command : commands_)
            if (command.scope == scope &&
                std::find(command.keys.begin(), command.keys.end(), chord) != command.keys.end())
                return &command;
    return nullptr;
}

const Command* Registry::FindConflict(const std::string& id, const KeyChord& chord) const {
    const Command* self = Find(id);
    if (!self)
        return nullptr;
    for (const Command& other : commands_) {
        if (other.id == id)
            continue;
        const bool overlap = other.scope == self->scope || other.scope == Scope::Global ||
                             self->scope == Scope::Global;
        if (overlap && std::find(other.keys.begin(), other.keys.end(), chord) != other.keys.end())
            return &other;
    }
    return nullptr;
}

bool Registry::Rebind(const std::string& id, std::vector<KeyChord> keys, std::string& error) {
    Command* command = FindMutable(id);
    if (!command) {
        error = "不明なコマンドです: " + id;
        return false;
    }
    for (const KeyChord& chord : keys)
        if (const Command* other = FindConflict(id, chord)) {
            error = ChordToText(chord) + " は「" + other->label + "」で使用中です。";
            return false;
        }
    command->keys = keys;
    overrides_[id] = std::move(keys);
    return true;
}

void Registry::ResetBinding(const std::string& id) {
    overrides_.erase(id);
    if (Command* command = FindMutable(id))
        command->keys = command->defaults;
}

void Registry::ResetAllBindings() {
    overrides_.clear();
    for (Command& command : commands_)
        command.keys = command.defaults;
}

void Registry::ApplyGizmoDefaults() {
    const bool unity = gizmoKeymap_ == GizmoKeymap::Unity;
    const std::pair<const char*, int> keys[] = {
        {"gizmo.translate", unity ? ImGuiKey_W : ImGuiKey_G},
        {"gizmo.rotate", unity ? ImGuiKey_E : ImGuiKey_R},
        {"gizmo.scale", unity ? ImGuiKey_R : ImGuiKey_S},
    };
    for (const auto& [id, key] : keys)
        if (Command* command = FindMutable(id)) {
            command->defaults = {Key(key)};
            if (!overrides_.contains(id))
                command->keys = command->defaults;
        }
}

void Registry::SetGizmoKeymap(GizmoKeymap keymap) {
    gizmoKeymap_ = keymap;
    ApplyGizmoDefaults();
}

std::string Registry::KeyText(const std::string& id) const {
    const Command* command = Find(id);
    return command && !command->keys.empty() ? ChordToText(command->keys.front()) : std::string{};
}

std::string Registry::SaveOverrides() const {
    VisualScriptJson::JsonValue root, bindings;
    root.type = VisualScriptJson::JsonValue::Type::Object;
    bindings.type = VisualScriptJson::JsonValue::Type::Object;
    for (const auto& [id, keys] : overrides_) {
        VisualScriptJson::JsonValue list;
        list.type = VisualScriptJson::JsonValue::Type::Array;
        for (const KeyChord& chord : keys) {
            VisualScriptJson::JsonValue item;
            item.type = VisualScriptJson::JsonValue::Type::String;
            item.string = ChordToText(chord);
            list.array.push_back(std::move(item));
        }
        bindings.object[id] = std::move(list);
    }
    VisualScriptJson::JsonValue version;
    version.type = VisualScriptJson::JsonValue::Type::Number;
    version.number = 1;
    root.object["version"] = std::move(version);
    root.object["bindings"] = std::move(bindings);
    return VisualScriptJson::Dump(root);
}

bool Registry::LoadOverrides(const std::string& text, std::string& error) {
    VisualScriptJson::JsonValue root;
    if (!VisualScriptJson::JsonParser(text).Parse(root, error))
        return false;
    const auto* bindings = root.Find("bindings");
    if (!bindings || bindings->type != VisualScriptJson::JsonValue::Type::Object) {
        error = "bindings がありません。";
        return false;
    }
    ResetAllBindings();
    std::string problems;
    for (const auto& [id, list] : bindings->object) {
        std::vector<KeyChord> keys;
        bool valid = list.type == VisualScriptJson::JsonValue::Type::Array;
        for (const auto& item : list.array) {
            KeyChord chord;
            if (item.type != VisualScriptJson::JsonValue::Type::String || !ParseChord(item.string, chord)) {
                valid = false;
                break;
            }
            keys.push_back(chord);
        }
        std::string reason = "キーの形式が不正です。";
        if (!valid || !Rebind(id, std::move(keys), reason))
            problems += id + ": " + reason + " ";
    }
    // One bad entry must not cost the user every other binding, so it is reported, not fatal.
    error = problems;
    return true;
}

std::vector<const Command*> Registry::Search(const std::string& query,
                                             const std::vector<std::string>& recent) const {
    struct Row {
        const Command* command;
        int score, recentRank, order;
    };
    std::vector<Row> rows;
    for (size_t i = 0; i < commands_.size(); ++i) {
        const Command& command = commands_[i];
        // The label counts most; the English id and keywords let a query work without an IME.
        const int score = (std::max)({MatchScore(query, command.label) * 2,
                                      MatchScore(query, command.id),
                                      MatchScore(query, command.keywords),
                                      MatchScore(query, command.category)});
        if (score == 0)
            continue;
        const auto it = std::find(recent.begin(), recent.end(), command.id);
        rows.push_back({&command, score,
                        it == recent.end() ? INT32_MAX : static_cast<int>(it - recent.begin()),
                        static_cast<int>(i)});
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        if (a.score != b.score)
            return a.score > b.score;
        if (a.recentRank != b.recentRank)
            return a.recentRank < b.recentRank;
        return a.order < b.order;
    });
    std::vector<const Command*> result;
    result.reserve(rows.size());
    for (const Row& row : rows)
        result.push_back(row.command);
    return result;
}

#ifdef USE_IMGUI
namespace {

Scope ScopeOfWindow(const ImGuiWindow* window) {
    static const std::pair<ImGuiID, Scope> windows[] = {
        {ImHashStr("シーンビュー###Scene View"), Scope::Scene},
        {ImHashStr("ヒエラルキー###Hierarchy"), Scope::Hierarchy},
        {ImHashStr("ゲーム構成###Game Composition"), Scope::Composition},
        {ImHashStr("ビジュアルスクリプト###Visual Script"), Scope::VisualScript},
        {ImHashStr("シェーダーグラフ###Shader Graph"), Scope::ShaderGraph},
        {ImHashStr("材質###Material Asset"), Scope::Material},
        {ImHashStr("UI編集###UI Editor"), Scope::UIEditor},
    };
    for (; window != nullptr; window = window->ParentWindow)
        for (const auto& [id, scope] : windows)
            if (window->ID == id)
                return scope;
    return Scope::Global;
}

} // namespace

void Service::Update() {
    ImGuiContext* context = ImGui::GetCurrentContext();
    if (context == nullptr)
        return;
    const int frame = ImGui::GetFrameCount();
    if (context == context_ && frame == frame_)
        return;
    context_ = context;
    frame_ = frame;
    fired_.clear();
    firedByTrigger_ = false;
    focusScope_ = ScopeOfWindow(context->NavWindow);
    if (!pendingTrigger_.empty()) {
        if (--triggerDelay_ <= 0) {
            fired_ = std::exchange(pendingTrigger_, {});
            firedByTrigger_ = true;
        }
        return;
    }
    if (suspended_ || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
        return;

    const ImGuiIO& io = ImGui::GetIO();
    const bool typing = io.WantTextInput || ImGui::IsAnyItemActive();
    // Focus decides first, so Delete stays with Hierarchy while the mouse rests on the Scene
    // View. A hovered Scene View then supplies the keys the focused panel does not use.
    std::vector<Scope> scopes{focusScope_};
    if (focusScope_ != Scope::Scene && ScopeOfWindow(context->HoveredWindow) == Scope::Scene)
        scopes.push_back(Scope::Scene);
    if (focusScope_ != Scope::Global)
        scopes.push_back(Scope::Global);

    for (const int key : BindableKeys()) {
        if (!ImGui::IsKeyPressed(static_cast<ImGuiKey>(key), true))
            continue;
        const KeyChord chord{key, io.KeyCtrl, io.KeyShift, io.KeyAlt};
        const Command* command = registry_.Resolve(chord, scopes);
        if (!command || (typing && !command->whileTyping))
            continue;
        if (!command->repeat && !ImGui::IsKeyPressed(static_cast<ImGuiKey>(key), false))
            continue;
        fired_ = command->id;
        return;
    }
}

bool Service::Pressed(const std::string& id) {
    Update();
    return fired_ == id;
}

bool Service::Triggered(const std::string& id) {
    Update();
    return firedByTrigger_ && fired_ == id;
}

void Service::Trigger(const std::string& id) {
    pendingTrigger_ = id;
    // Two frames: closing a popup leaves its text field active until the frame after next.
    triggerDelay_ = 2;
}

Scope Service::FocusScope() {
    Update();
    return focusScope_;
}

Service& Get() {
    static Service service;
    return service;
}
#endif

} // namespace EditorCommands
#endif // USE_IMGUI
