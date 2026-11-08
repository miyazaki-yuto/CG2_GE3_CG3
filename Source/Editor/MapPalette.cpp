#include "MapPalette.h"

#include "TeamWorkspace.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace {
namespace fs = std::filesystem;
using Json = TeamWorkspace::Json;

std::string Text(const fs::path& path) {
    const auto text = path.generic_u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

bool ReadFile(const fs::path& path, std::string& text) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return true;
}

bool WriteFile(const fs::path& path, const std::string& text, std::string& error) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
    if (!file) {
        error = "ファイルに書き込めません: " + Text(path);
        return false;
    }
    return true;
}

float Number(const Json& object, const char* key, float fallback) {
    const auto* value = object.Find(key);
    return value != nullptr && value->type == Json::Type::Number ? static_cast<float>(value->number) : fallback;
}
bool Boolean(const Json& object, const char* key, bool fallback) {
    const auto* value = object.Find(key);
    return value != nullptr && value->type == Json::Type::Boolean ? value->boolean : fallback;
}
std::string String(const Json& object, const char* key, const std::string& fallback = {}) {
    const auto* value = object.Find(key);
    return value != nullptr && value->type == Json::Type::String ? value->string : fallback;
}
} // namespace

const MapPaletteEntry* MapPalette::Find(const std::string& guid) const {
    for (const auto& entry : entries) {
        if (!guid.empty() && entry.guid == guid) return &entry;
    }
    return nullptr;
}

size_t MapPalette::Add(const std::string& guid, const std::string& label) {
    for (size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].guid == guid) return i;
    }
    MapPaletteEntry entry;
    entry.guid = guid;
    entry.name = label.empty() ? guid : label;
    entries.push_back(std::move(entry));
    return entries.size() - 1;
}

std::vector<std::string> MapPalette::Categories() const {
    std::vector<std::string> categories;
    for (const auto& entry : entries) {
        if (std::find(categories.begin(), categories.end(), entry.category) == categories.end()) categories.push_back(entry.category);
    }
    return categories;
}

bool MapPaletteFile::Load(const std::string& path, MapPalette& palette, std::string& error) {
    std::string text;
    if (!ReadFile(TeamWorkspace::Path(path), text)) {
        error = "パレットのファイルを開けません: " + path;
        return false;
    }
    Json root;
    if (!VisualScriptJson::JsonParser(text).Parse(root, error)) {
        error = "パレットのファイルが壊れています: " + error;
        return false;
    }
    if (String(root, "format") != "CG2MapPalette") {
        error = "マップのパレットのファイルではありません: " + path;
        return false;
    }
    MapPalette loaded;
    loaded.name = String(root, "name", loaded.name);
    if (const auto* entries = root.Find("entries"); entries != nullptr && entries->type == Json::Type::Array) {
        for (const auto& item : entries->array) {
            MapPaletteEntry entry;
            entry.guid = String(item, "guid");
            if (entry.guid.empty()) continue;
            entry.name = String(item, "name", entry.guid);
            entry.category = String(item, "category", entry.category);
            entry.gridSize = (std::max)(0.0f, Number(item, "gridSize", 0));
            entry.scale = (std::max)(0.001f, Number(item, "scale", 1));
            entry.yawDegrees = Number(item, "yaw", 0);
            entry.collider = Boolean(item, "collider", true);
            entry.shapeCollider = Boolean(item, "shapeCollider", false);
            entry.randomYaw = Boolean(item, "randomYaw", false);
            entry.randomScaleMin = (std::max)(0.001f, Number(item, "randomScaleMin", 1));
            entry.randomScaleMax = (std::max)(entry.randomScaleMin, Number(item, "randomScaleMax", 1));
            loaded.entries.push_back(std::move(entry));
        }
    }
    palette = std::move(loaded);
    error.clear();
    return true;
}

bool MapPaletteFile::Save(const std::string& path, const MapPalette& palette, std::string& error) {
    auto root = TeamWorkspace::Object();
    root.object["format"] = TeamWorkspace::String("CG2MapPalette");
    root.object["version"] = TeamWorkspace::Number(1);
    root.object["name"] = TeamWorkspace::String(palette.name);
    auto entries = TeamWorkspace::Array();
    for (const auto& entry : palette.entries) {
        auto item = TeamWorkspace::Object();
        item.object["guid"] = TeamWorkspace::String(entry.guid);
        item.object["name"] = TeamWorkspace::String(entry.name);
        item.object["category"] = TeamWorkspace::String(entry.category);
        item.object["gridSize"] = TeamWorkspace::Number(entry.gridSize);
        item.object["scale"] = TeamWorkspace::Number(entry.scale);
        item.object["yaw"] = TeamWorkspace::Number(entry.yawDegrees);
        item.object["collider"] = TeamWorkspace::Boolean(entry.collider);
        item.object["shapeCollider"] = TeamWorkspace::Boolean(entry.shapeCollider);
        item.object["randomYaw"] = TeamWorkspace::Boolean(entry.randomYaw);
        item.object["randomScaleMin"] = TeamWorkspace::Number(entry.randomScaleMin);
        item.object["randomScaleMax"] = TeamWorkspace::Number(entry.randomScaleMax);
        entries.array.push_back(std::move(item));
    }
    root.object["entries"] = std::move(entries);
    return WriteFile(TeamWorkspace::Path(path), VisualScriptJson::Dump(root, true) + "\n", error);
}

std::vector<std::string> MapPaletteFile::List(const std::string& projectRoot) {
    std::vector<std::string> paths;
    std::error_code ec;
    const auto folder = TeamWorkspace::Path(projectRoot) / "Resources" / "MapPalettes";
    for (const auto& entry : fs::directory_iterator(folder, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == kExtension) {
            paths.push_back(Text(entry.path().lexically_relative(TeamWorkspace::Path(projectRoot))));
        }
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}

std::string MapPaletteFile::DefaultPath(const std::string& projectRoot) {
    (void)projectRoot;
    return "Resources/MapPalettes/Default.mappalette";
}

bool MapHotbar::Load(const std::string& projectRoot, std::string& error) {
    std::string text;
    if (!ReadFile(TeamWorkspace::Path(TeamWorkspace::LocalDirectory(projectRoot)) / "MapEditor.json", text)) {
        error.clear();
        return false; // Nothing saved yet.
    }
    Json root;
    if (!VisualScriptJson::JsonParser(text).Parse(root, error)) return false;
    palettePath = String(root, "palette");
    selected = std::clamp(static_cast<int>(Number(root, "selected", 0)), 0, kSlots - 1);
    grid = Boolean(root, "grid", true);
    gridSize = std::clamp(Number(root, "gridSize", 1), 0.125f, 16.0f);
    slots = {};
    if (const auto* list = root.Find("slots"); list != nullptr && list->type == Json::Type::Array) {
        for (size_t i = 0; i < list->array.size() && i < slots.size(); ++i) {
            if (list->array[i].type == Json::Type::String) slots[i] = list->array[i].string;
        }
    }
    error.clear();
    return true;
}

bool MapHotbar::Save(const std::string& projectRoot, std::string& error) const {
    auto root = TeamWorkspace::Object();
    root.object["palette"] = TeamWorkspace::String(palettePath);
    root.object["selected"] = TeamWorkspace::Number(selected);
    root.object["grid"] = TeamWorkspace::Boolean(grid);
    root.object["gridSize"] = TeamWorkspace::Number(gridSize);
    auto list = TeamWorkspace::Array();
    for (const auto& slot : slots) list.array.push_back(TeamWorkspace::String(slot));
    root.object["slots"] = std::move(list);
    return WriteFile(TeamWorkspace::Path(TeamWorkspace::LocalDirectory(projectRoot)) / "MapEditor.json",
                     VisualScriptJson::Dump(root, true) + "\n", error);
}
