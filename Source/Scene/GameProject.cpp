#include "GameProject.h"
#include "AssetManager.h"
#include "VisualScriptAuthoring.h"
#include <algorithm>
#include <filesystem>
#include <set>

namespace {
std::filesystem::path Path(const std::string &text) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t *>(text.data()), text.size()));
}
} // namespace
bool GameInfo::Validate(std::string& error) const {
    // The name and company become folder names on the player's PC.
    const auto safeFolder = [](const std::string& text) {
        if (text.size() > 64 || text == "." || text == ".." || text.ends_with('.') ||
            text.ends_with(' '))
            return false;
        return text.find_first_of("\\/:*?\"<>|") == std::string::npos;
    };
    if (!safeFolder(name) || !safeFolder(company)) {
        error = "ゲーム名と会社名は64バイト以内にし、\\ / : * ? \" < > | は使わないでください。";
        return false;
    }
    if (windowWidth < 320 || windowWidth > 16384 || windowHeight < 240 || windowHeight > 16384) {
        error = "ウィンドウサイズは320×240以上にしてください。";
        return false;
    }
    if (!iconPath.empty() && !iconPath.ends_with(".ico")) {
        error = "アイコンには.icoファイルを指定してください。";
        return false;
    }
    error.clear();
    return true;
}
bool GameProject::SetInfo(const GameInfo& info, std::string& error) {
    auto state = state_;
    state.info = info;
    return Commit(std::move(state), error);
}
bool GameProject::Validate(const State &state, std::string &error) {
    if (!state.info.Validate(error)) {
        return false;
    }
    if (state.sceneOrder.size() > 1024) {
        error = "構成に追加できるシーンは1024件までです。";
        return false;
    }
    std::set<std::string> seen;
    for (const auto &guid : state.sceneOrder) {
        if (guid.empty() || guid.size() > 128 || !seen.insert(guid).second) {
            error = "シーンGUIDが不正、または重複しています。";
            return false;
        }
    }
    if ((state.sceneOrder.empty() && !state.startupSceneGuid.empty()) ||
        (!state.sceneOrder.empty() && !seen.contains(state.startupSceneGuid))) {
        error = "起動シーンを構成内から指定してください。";
        return false;
    }
    for (const auto& [guid, settings] : state.transitions) {
        if (!seen.contains(guid)) {
            error = "トランジションの対象シーンが構成にありません。";
            return false;
        }
        if (!settings.Validate(error))
            return false;
    }
    error.clear();
    return true;
}
bool GameProject::Contains(const std::string &guid) const {
    return std::find(state_.sceneOrder.begin(), state_.sceneOrder.end(), guid) !=
           state_.sceneOrder.end();
}
bool GameProject::Commit(State state, std::string &error) {
    if (!Validate(state, error)) {
        return false;
    }
    if (state == state_) {
        return true;
    }
    history_.resize(cursor_);
    history_.push_back({state_, state});
    if (history_.size() > 100) {
        history_.erase(history_.begin());
    }
    cursor_ = history_.size();
    state_ = std::move(state);
    return true;
}
bool GameProject::Add(const std::string &guid, std::string &error) {
    if (Contains(guid)) {
        error = "このシーンは登録済みです。";
        return false;
    }
    auto state = state_;
    state.sceneOrder.push_back(guid);
    if (state.startupSceneGuid.empty()) {
        state.startupSceneGuid = guid;
    }
    return Commit(std::move(state), error);
}
bool GameProject::Remove(const std::string &guid, std::string &error) {
    if (!Contains(guid)) {
        error = "シーンが構成にありません。";
        return false;
    }
    auto state = state_;
    std::erase(state.sceneOrder, guid);
    state.transitions.erase(guid);
    if (state.startupSceneGuid == guid) {
        state.startupSceneGuid =
            state.sceneOrder.empty() ? std::string{} : state.sceneOrder.front();
    }
    return Commit(std::move(state), error);
}
bool GameProject::Move(const std::string &guid, size_t destination, std::string &error) {
    if (!Contains(guid) || destination >= state_.sceneOrder.size()) {
        error = "並べ替え先が不正です。";
        return false;
    }
    auto state = state_;
    std::erase(state.sceneOrder, guid);
    state.sceneOrder.insert(state.sceneOrder.begin() + static_cast<std::ptrdiff_t>(destination),
                            guid);
    return Commit(std::move(state), error);
}
bool GameProject::SetStartup(const std::string &guid, std::string &error) {
    auto state = state_;
    state.startupSceneGuid = guid;
    return Commit(std::move(state), error);
}
SceneTransitionSettings GameProject::TransitionFor(const std::string& guid) const {
    auto it = state_.transitions.find(guid);
    return it == state_.transitions.end() ? SceneTransitionSettings{} : it->second;
}
bool GameProject::SetTransition(const std::string& guid, const SceneTransitionSettings& settings,
                                std::string& error) {
    if (!Contains(guid)) {
        error = "トランジションの対象シーンが構成にありません。";
        return false;
    }
    if (!settings.Validate(error))
        return false;
    auto state = state_;
    if (settings.kind == SceneTransitionSettings::Kind::None)
        state.transitions.erase(guid);
    else
        state.transitions[guid] = settings;
    return Commit(std::move(state), error);
}
bool GameProject::RemoveTransition(const std::string& guid, std::string& error) {
    auto settings = TransitionFor(guid);
    settings.kind = SceneTransitionSettings::Kind::None;
    return SetTransition(guid, settings, error);
}
bool GameProject::Undo() {
    if (!CanUndo()) {
        return false;
    }
    state_ = history_[--cursor_].before;
    return true;
}
bool GameProject::Redo() {
    if (!CanRedo()) {
        return false;
    }
    state_ = history_[cursor_++].after;
    return true;
}
std::string GameProject::ToJson() const {
    using namespace VisualScriptJson;
    auto root = Object();
    root.object = {{"format", String("CG2GameProject")},
                   {"version", Number(2)},
                   {"startupSceneGuid", String(state_.startupSceneGuid)},
                   {"sceneOrder", Array()}};
    for (const auto &guid : state_.sceneOrder) {
        root.object["sceneOrder"].array.push_back(String(guid));
    }
    auto transitions = Object();
    for (const auto& [guid, t] : state_.transitions) {
        auto value = Object();
        const char* kind = t.kind == SceneTransitionSettings::Kind::Fade       ? "fade"
                           : t.kind == SceneTransitionSettings::Kind::WipeLeft ? "wipeLeft"
                                                                               : "wipeRight";
        value.object = {{"kind", String(kind)},
                        {"outSeconds", Number(t.outSeconds)},
                        {"holdSeconds", Number(t.holdSeconds)},
                        {"inSeconds", Number(t.inSeconds)},
                        {"smooth", Boolean(t.smooth)},
                        {"color", Array()}};
        for (float c : t.color)
            value.object["color"].array.push_back(Number(c));
        transitions.object[guid] = value;
    }
    root.object["transitions"] = transitions;
    // Written only when set, so projects that do not use it keep their file and version.
    if (!state_.info.IsDefault()) {
        root.object["version"] = Number(3);
        auto game = Object();
        game.object = {{"name", String(state_.info.name)},
                       {"company", String(state_.info.company)},
                       {"iconPath", String(state_.info.iconPath)},
                       {"windowWidth", Number(state_.info.windowWidth)},
                       {"windowHeight", Number(state_.info.windowHeight)},
                       {"startFullscreen", Boolean(state_.info.startFullscreen)}};
        root.object["game"] = std::move(game);
    }
    return Dump(root, true) + "\n";
}
bool GameProject::LoadJson(const std::string &text, std::string &error) {
    using namespace VisualScriptJson;
    JsonValue root;
    if (!JsonParser(text).Parse(root, error)) {
        return false;
    }
    const auto *format = root.Find("format");
    const auto *version = root.Find("version");
    const auto *startup = root.Find("startupSceneGuid");
    const auto *scenes = root.Find("sceneOrder");
    if (root.type != JsonValue::Type::Object ||
        root.object.size() < 4 || root.object.size() > 6 || format == nullptr ||
        format->type != JsonValue::Type::String || format->string != "CG2GameProject" ||
        version == nullptr || version->type != JsonValue::Type::Number ||
        (version->number != 1 && version->number != 2 && version->number != 3) || startup == nullptr ||
        startup->type != JsonValue::Type::String || scenes == nullptr ||
        scenes->type != JsonValue::Type::Array) {
        error = "ゲーム構成JSONの形式が不正です。";
        return false;
    }
    State state;
    state.startupSceneGuid = startup->string;
    for (const auto &item : scenes->array) {
        if (item.type != JsonValue::Type::String) {
            error = "sceneOrderにはGUIDを指定してください。";
            return false;
        }
        state.sceneOrder.push_back(item.string);
    }
    const auto* transitions = root.Find("transitions");
    const auto* game = root.Find("game");
    if ((version->number == 2 && (!transitions || root.object.size() != 5)) ||
        (version->number == 3 && (!transitions || !game || root.object.size() != 6))) {
        error = "構成のトランジション情報がありません。";
        return false;
    }
    if (game) {
        const auto readText = [game](const char* key, std::string& out) {
            const auto* value = game->Find(key);
            if (value == nullptr || value->type != JsonValue::Type::String)
                return false;
            out = value->string;
            return true;
        };
        const auto number = [game](const char* key, int& out) {
            const auto* value = game->Find(key);
            if (value == nullptr || value->type != JsonValue::Type::Number)
                return false;
            out = static_cast<int>(value->number);
            return true;
        };
        const auto* fullscreen = game->Find("startFullscreen");
        if (game->type != JsonValue::Type::Object || !readText("name", state.info.name) ||
            !readText("company", state.info.company) || !readText("iconPath", state.info.iconPath) ||
            !number("windowWidth", state.info.windowWidth) ||
            !number("windowHeight", state.info.windowHeight) || !fullscreen ||
            fullscreen->type != JsonValue::Type::Boolean) {
            error = "ゲーム情報の形式が不正です。";
            return false;
        }
        state.info.startFullscreen = fullscreen->boolean;
    }
    if (version->number == 1 && (transitions || root.object.size() != 4)) {
        error = "旧形式の構成JSONが不正です。";
        return false;
    }
    if (transitions) {
        if (transitions->type != JsonValue::Type::Object) {
            error = "transitionsにはオブジェクトが必要です。";
            return false;
        }
        for (const auto& [guid, value] : transitions->object) {
            SceneTransitionSettings t;
            const auto* kind = value.Find("kind");
            const auto* out = value.Find("outSeconds");
            const auto* hold = value.Find("holdSeconds");
            const auto* in = value.Find("inSeconds");
            const auto* smooth = value.Find("smooth");
            const auto* color = value.Find("color");
            if (value.type != JsonValue::Type::Object || value.object.size() != 6 || !kind ||
                kind->type != JsonValue::Type::String || !out ||
                out->type != JsonValue::Type::Number || !hold ||
                hold->type != JsonValue::Type::Number || !in ||
                in->type != JsonValue::Type::Number || !smooth ||
                smooth->type != JsonValue::Type::Boolean || !color ||
                color->type != JsonValue::Type::Array || color->array.size() != 3) {
                error = "トランジション設定の形式が不正です。";
                return false;
            }
            if (kind->string == "fade")
                t.kind = SceneTransitionSettings::Kind::Fade;
            else if (kind->string == "wipeLeft")
                t.kind = SceneTransitionSettings::Kind::WipeLeft;
            else if (kind->string == "wipeRight")
                t.kind = SceneTransitionSettings::Kind::WipeRight;
            else {
                error = "トランジションの種類が不正です。";
                return false;
            }
            t.outSeconds = static_cast<float>(out->number);
            t.holdSeconds = static_cast<float>(hold->number);
            t.inSeconds = static_cast<float>(in->number);
            t.smooth = smooth->boolean;
            for (size_t i = 0; i < 3; ++i) {
                if (color->array[i].type != JsonValue::Type::Number) {
                    error = "色には数値が必要です。";
                    return false;
                }
                t.color[i] = static_cast<float>(color->array[i].number);
            }
            state.transitions[guid] = t;
        }
    }
    if (!Validate(state, error)) {
        return false;
    }
    state_ = saved_ = std::move(state);
    history_.clear();
    cursor_ = 0;
    return true;
}
bool GameProject::Load(const std::string &path, std::string &error) {
    std::string text;
    if (!VisualScriptAuthoring::ReadText(path, text, error)) {
        return false;
    }
    GameProject loaded = *this;
    if (!loaded.LoadJson(text, error)) {
        return false;
    }
    loaded.path_ = path;
    loaded.diskText_ = text;
    loaded.diskKnown_ = loaded.diskExists_ = true;
    *this = std::move(loaded);
    return true;
}
bool GameProject::HasExternalChange() const {
    std::error_code ec;
    const bool exists = std::filesystem::exists(Path(path_), ec);
    if (ec) {
        return true;
    }
    if (!diskKnown_) {
        return exists;
    }
    if (exists != diskExists_) {
        return true;
    }
    if (!exists) {
        return false;
    }
    std::string text, error;
    return !VisualScriptAuthoring::ReadText(path_, text, error) || text != diskText_;
}
bool GameProject::Save(std::string &error, bool overwriteExternal) {
    if (!Validate(state_, error)) {
        return false;
    }
    if (!overwriteExternal && HasExternalChange()) {
        error =
            "構成ファイルが外部で変更されています。再読み込みか明示的な上書きを選択してください。";
        return false;
    }
    const auto text = ToJson();
    if (!VisualScriptAuthoring::WriteText(path_, text, error)) {
        return false;
    }
    saved_ = state_;
    diskText_ = text;
    diskKnown_ = diskExists_ = true;
    return true;
}
bool GameProject::ValidateAssets(AssetManager &assets, std::string &error) const {
    assets.RefreshAssets();
    if (!Validate(state_, error)) {
        return false;
    }
    if (state_.sceneOrder.empty()) {
        error = "ゲーム構成にシーンを追加してください。";
        return false;
    }
    for (const auto &guid : state_.sceneOrder) {
        const auto *asset = assets.FindAsset(guid);
        if (asset == nullptr || asset->type != AssetType::Scene ||
            assets.GetAssetPath(guid).empty()) {
            error = "シーンGUIDを解決できません: " + guid;
            return false;
        }
    }
    error.clear();
    return true;
}
