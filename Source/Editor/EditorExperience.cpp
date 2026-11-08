#include "EditorExperience.h"

#include "TeamWorkspace.h"

#include <filesystem>
#include <fstream>

namespace {
std::filesystem::path File(const std::string& root) {
    return TeamWorkspace::Path(TeamWorkspace::LocalDirectory(root)) / "Experience.json";
}
} // namespace

const char* EditorExperience::Name(Level level) {
    switch (level) {
    case Level::Simple: return "かんたん";
    case Level::Standard: return "標準";
    default: return "詳細";
    }
}

const char* EditorExperience::Description(Level level) {
    switch (level) {
    case Level::Simple:
        return "はじめての人向け。描画の設定やパフォーマンスなど、触ると壊れやすい画面と上級者向けの項目を隠します。";
    case Level::Standard: return "すべての画面と項目を表示します。";
    default: return "標準に加えて、IDや内部の値、ノードの詳しい設定も表示します。";
    }
}

bool EditorExperience::Load(const std::string& root, Level& level) {
    std::ifstream file(File(root), std::ios::binary);
    if (!file) return false;
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    TeamWorkspace::Json value;
    std::string error;
    if (!VisualScriptJson::JsonParser(text).Parse(value, error)) return false;
    const auto* saved = value.Find("level");
    if (saved == nullptr || saved->type != TeamWorkspace::Json::Type::String) return false;
    if (saved->string == "simple") level = Level::Simple;
    else if (saved->string == "standard") level = Level::Standard;
    else if (saved->string == "detailed") level = Level::Detailed;
    else return false;
    return true;
}

bool EditorExperience::Save(const std::string& root, Level level) {
    std::error_code ec;
    std::filesystem::create_directories(File(root).parent_path(), ec);
    auto value = TeamWorkspace::Object();
    value.object["level"] = TeamWorkspace::String(level == Level::Simple ? "simple" : level == Level::Standard ? "standard" : "detailed");
    std::ofstream file(File(root), std::ios::binary | std::ios::trunc);
    file << VisualScriptJson::Dump(value, true);
    return static_cast<bool>(file);
}

bool EditorExperience::ShowsAdvancedPanels(Level level) { return level != Level::Simple; }
bool EditorExperience::ShowsObjectDetails(Level level) { return level != Level::Simple; }

bool EditorExperience::ShowsComponent(Level level, int type) {
    if (level != Level::Simple) return true;
    // The inspector's list: 2 triangle renderer, 8 spot light, 11 OBB collider, 18 C++ script,
    // 19 the old shared movement, 20 the old player camera, 21 scroll view. The rest are what a first
    // game needs.
    switch (type) {
    case 2: case 8: case 11: case 18: case 19: case 20: case 21: return false;
    default: return true;
    }
}
