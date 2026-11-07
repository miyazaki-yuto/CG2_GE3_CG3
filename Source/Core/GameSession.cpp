#include "GameSession.h"
#include "SceneNavigator.h"
#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <utility>

namespace {
bool ValidName(const std::string& name) {
    return !name.empty() && name.size() <= 128 && name.find_first_of("\r\n\t") == std::string::npos && name.find('\0') == std::string::npos;
}
bool ValidSlot(const std::string& slot) {
    if (slot.empty() || slot.size() > 64) { return false; }
    for (unsigned char c : slot) {
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) { return false; }
    }
    return true;
}
}
bool GameSession::Set(const std::string& name, const SharedGameValue& value, std::string& error) {
    if (!ValidName(name) || !std::isfinite(value.number) || !std::isfinite(value.vector.x) || !std::isfinite(value.vector.y) || !std::isfinite(value.vector.z) ||
        static_cast<int>(value.type) < 0 || static_cast<int>(value.type) > 2) { error = "共有変数の名前・型・値が不正です。"; return false; }
    const auto it = values_.find(name);
    if (it != values_.end() && it->second.type != value.type) { error = "共有変数の型が一致しません: " + name; return false; }
    if (it == values_.end() && values_.size() >= 1024) { error = "共有変数は1024件以内です。"; return false; }
    values_[name] = value; error.clear(); return true;
}
const SharedGameValue* GameSession::Find(const std::string& name) const {
    const auto it = values_.find(name); return it == values_.end() ? nullptr : &it->second;
}
bool GameSession::SaveFile(const std::filesystem::path& path, std::string& error) const {
    std::error_code ec;
    if (path.has_parent_path()) { std::filesystem::create_directories(path.parent_path(),ec); }
    if (ec) { error = "セーブ先を作成できません。"; return false; }
    auto temp = path; temp += L".tmp";
    {
        std::ofstream out(temp,std::ios::binary | std::ios::trunc);
        out << "CG2GameData 1\n" << values_.size() << '\n' << std::setprecision(9);
        for (const auto& [name,value] : values_) {
            out << std::quoted(name) << ' ' << static_cast<int>(value.type) << ' ' << value.boolean << ' ' << value.number << ' '
                << value.vector.x << ' ' << value.vector.y << ' ' << value.vector.z << '\n';
        }
        out.flush();
        if (!out.good()) { error = "セーブの書き込みに失敗しました。"; out.close(); std::filesystem::remove(temp,ec); return false; }
    }
    if (!MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = "セーブの置き換えに失敗しました (Win32 " + std::to_string(GetLastError()) + ")。"; std::filesystem::remove(temp,ec); return false;
    }
    error.clear(); return true;
}
bool GameSession::LoadFile(const std::filesystem::path& path, std::string& error) {
    std::error_code ec;
    if (std::filesystem::file_size(path,ec) > 1024*1024 || ec) { error = "セーブがないか、大きすぎます。"; return false; }
    std::ifstream in(path,std::ios::binary);
    std::string magic; int version = 0; size_t count = 0;
    if (!(in >> magic >> version >> count) || magic != "CG2GameData" || version != 1 || count > 1024) { error = "セーブ形式が不正です。"; return false; }
    GameSession loaded;
    for (size_t i = 0; i < count; ++i) {
        std::string name; int type = 0; int boolean = 0; SharedGameValue value;
        if (!(in >> std::quoted(name) >> type >> boolean >> value.number >> value.vector.x >> value.vector.y >> value.vector.z) ||
            type < 0 || type > 2 || boolean < 0 || boolean > 1 || loaded.Find(name) != nullptr) { error = "共有変数のセーブが壊れています。"; return false; }
        value.type = static_cast<SharedGameValue::Type>(type); value.boolean = boolean != 0;
        if (!loaded.Set(name,value,error)) { return false; }
    }
    in >> std::ws;
    if (!in.eof()) { error = "セーブ末尾に不正なデータがあります。"; return false; }
    // Preserve newly introduced project defaults, but validate all saved types before commit.
    auto merged = values_;
    for (const auto& [name,value] : loaded.values_) {
        const auto it = merged.find(name);
        if (it != merged.end() && it->second.type != value.type) { error = "セーブと共有変数の型が一致しません: " + name; return false; }
        merged[name] = value;
    }
    if (merged.size() > 1024) { error = "共有変数の上限を超えています。"; return false; }
    values_ = std::move(merged); error.clear(); return true;
}
bool GameSession::Save(const std::string& slot, std::string& error) const {
    if (!ValidSlot(slot)) { error = "セーブSlot名は英数字・_・- の64文字以内です。"; return false; }
    return SaveFile(saveDirectory_/(slot+".sav"),error);
}
bool GameSession::Load(const std::string& slot, std::string& error) {
    if (!ValidSlot(slot)) { error = "セーブSlot名が不正です。"; return false; }
    return LoadFile(saveDirectory_/(slot+".sav"),error);
}
bool GameSession::HasSave(const std::string& slot) const {
    std::error_code ec;
    return ValidSlot(slot) && std::filesystem::is_regular_file(saveDirectory_/(slot+".sav"),ec);
}
bool GameSession::DeleteSave(const std::string& slot, std::string& error) {
    if (!ValidSlot(slot)) { error = "セーブSlot名が不正です。"; return false; }
    std::error_code ec;
    std::filesystem::remove(saveDirectory_/(slot+".sav"),ec);
    if (ec) { error = "セーブを削除できません: " + slot; return false; }
    std::filesystem::remove(SceneStateFile(slot),ec);
    if (ec) { error = "セーブを削除できません: " + slot; return false; }
    error.clear(); return true;
}
std::vector<GameSession::SaveSlot> GameSession::ListSaves() const {
    std::vector<SaveSlot> slots;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(saveDirectory_,ec),end; it != end && !ec; it.increment(ec)) {
        if (it->path().extension() != ".sav" || !it->is_regular_file(ec)) { continue; }
        const auto name = it->path().stem().u8string();
        slots.push_back({std::string(reinterpret_cast<const char*>(name.data()),name.size()),it->last_write_time(ec)});
    }
    std::sort(slots.begin(),slots.end(),[](const SaveSlot& a,const SaveSlot& b) { return a.savedAt > b.savedAt; });
    return slots;
}
bool GameSession::RequestScene(const std::string& path, std::string& error) {
    if (transition_.Active() && !transition_.Initializing()) {
        error = "シーンのトランジション中です。";
        return false;
    }
    if (!pendingScene_.empty()) { error = "このフレームではシーン変更が予約済みです。"; return false; }
    const std::filesystem::path file(std::u8string(reinterpret_cast<const char8_t*>(path.data()),path.size()));
    std::error_code ec;
    bool snapshot = false;
    if (navigation_ != nullptr) { for (const auto& [guid, source] : navigation_->paths) { if (SceneNavigationState::PathKey(source) == SceneNavigationState::PathKey(path) && navigation_->snapshots.contains(guid)) { snapshot = true; break; } } }
    if (file.extension() != ".json" || (!snapshot && !std::filesystem::is_regular_file(file,ec))) { error = "Scene JSONを指定してください。"; return false; }
    pendingScene_ = path; error.clear(); return true;
}
std::string GameSession::ConsumeSceneRequest() { return std::exchange(pendingScene_,{}); }
