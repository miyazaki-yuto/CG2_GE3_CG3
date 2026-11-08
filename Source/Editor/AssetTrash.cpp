#include "AssetTrash.h"

#include "TeamWorkspace.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <set>

namespace {
namespace fs = std::filesystem;
using Json = TeamWorkspace::Json;

fs::path P(const std::string& text) { return TeamWorkspace::Path(text); }
std::string T(const fs::path& path) {
    const auto text = path.generic_u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}
fs::path TrashRoot(const std::string& projectRoot) { return P(projectRoot) / ".local" / "Trash"; }

std::string Lower(std::string text) {
    for (auto& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

// The path from the project root, or empty when the file is outside it.
std::string Relative(const std::string& projectRoot, const std::string& path) {
    std::error_code ec;
    const auto root = fs::weakly_canonical(P(projectRoot), ec);
    const auto full = fs::weakly_canonical(fs::absolute(P(path), ec), ec);
    if (ec) return {};
    const auto relative = full.lexically_relative(root);
    const auto text = T(relative);
    if (relative.empty() || text == "." || text.rfind("..", 0) == 0) return {};
    return text;
}

bool IsText(const fs::path& path) {
    static const std::set<std::string> kinds{".json", ".vscript", ".prefab", ".material", ".poststack", ".hlsl", ".txt", ".csv", ".uistyle"};
    return kinds.contains(Lower(T(path.extension())));
}

std::string ReadAll(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

std::string GuidOf(const fs::path& meta) {
    Json value;
    std::string error;
    if (!VisualScriptJson::JsonParser(ReadAll(meta)).Parse(value, error)) return {};
    const auto* guid = value.Find("guid");
    return guid != nullptr && guid->type == Json::Type::String ? guid->string : std::string{};
}

std::string Stamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    localtime_s(&local, &time);
    char text[32];
    std::strftime(text, sizeof(text), "%Y%m%d-%H%M%S", &local);
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    return std::string(text) + "-" + std::to_string(millis);
}

std::string When(const std::string& stamp) {
    // 20261107-153012-123 -> 2026/11/07 15:30
    if (stamp.size() < 15) return stamp;
    return stamp.substr(0, 4) + "/" + stamp.substr(4, 2) + "/" + stamp.substr(6, 2) + " " + stamp.substr(9, 2) + ":" + stamp.substr(11, 2);
}
} // namespace

std::vector<std::string> AssetTrash::Needles(const std::string& projectRoot, const std::string& path) {
    std::vector<std::string> needles;
    const auto add = [&](const fs::path& file) {
        const auto relative = Relative(projectRoot, T(file));
        if (!relative.empty()) needles.push_back(relative);
        std::error_code ec;
        if (fs::is_regular_file(fs::path(file) += ".meta", ec)) {
            const auto guid = GuidOf(fs::path(file) += ".meta");
            if (!guid.empty()) needles.push_back(guid);
        }
    };
    std::error_code ec;
    const auto target = P(path);
    if (fs::is_directory(target, ec)) {
        for (const auto& entry : fs::recursive_directory_iterator(target, ec)) {
            if (entry.is_regular_file() && entry.path().extension() != ".meta") add(entry.path());
        }
    } else {
        add(target);
    }
    std::sort(needles.begin(), needles.end());
    needles.erase(std::unique(needles.begin(), needles.end()), needles.end());
    return needles;
}

std::vector<AssetTrash::Usage> AssetTrash::FindUsages(const std::string& projectRoot, const std::string& resourcesRoot,
                                                      const std::vector<std::string>& needles, const std::vector<std::string>& skip) {
    std::vector<Usage> usages;
    if (needles.empty()) return usages;
    std::set<std::string> skipped;
    for (const auto& file : skip) skipped.insert(Lower(file));
    std::error_code ec;
    for (const auto& entry : fs::recursive_directory_iterator(P(resourcesRoot), fs::directory_options::skip_permission_denied, ec)) {
        if (!entry.is_regular_file() || !IsText(entry.path()) || entry.file_size(ec) > 16u * 1024 * 1024) continue;
        const auto relative = Relative(projectRoot, T(entry.path()));
        if (relative.empty() || skipped.contains(Lower(relative))) continue;
        bool inside = false;
        for (const auto& file : skip) {
            // A file inside a folder that is being deleted is not a "use" of it.
            if (!file.empty() && Lower(relative).rfind(Lower(file) + "/", 0) == 0) inside = true;
        }
        if (inside) continue;
        const auto text = ReadAll(entry.path());
        size_t count = 0;
        for (const auto& needle : needles) {
            for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size())) ++count;
        }
        if (count > 0) usages.push_back({relative, count});
    }
    std::sort(usages.begin(), usages.end(), [](const Usage& a, const Usage& b) { return a.file < b.file; });
    return usages;
}

bool AssetTrash::Move(const std::string& projectRoot, const std::string& path, Item& item, std::string& error) {
    const auto relative = Relative(projectRoot, path);
    if (relative.empty() || relative.rfind(".local/", 0) == 0) {
        error = "プロジェクトの中のファイルだけをゴミ箱へ移せます。";
        return false;
    }
    std::error_code ec;
    const auto source = P(projectRoot) / P(relative);
    if (!fs::exists(source, ec)) {
        error = "ファイルが見つかりません: " + relative;
        return false;
    }
    item.id = Stamp();
    item.originalPath = relative;
    item.when = When(item.id);
    item.directory = fs::is_directory(source, ec);
    const auto folder = TrashRoot(projectRoot) / item.id;
    const auto target = folder / P(relative);
    fs::create_directories(target.parent_path(), ec);
    if (ec) {
        error = "ゴミ箱のフォルダーを作れません: " + ec.message();
        return false;
    }
    // Written first: a move that stops halfway can still be put back by hand from this note.
    auto manifest = TeamWorkspace::Object();
    manifest.object["original"] = TeamWorkspace::String(relative);
    manifest.object["directory"] = TeamWorkspace::Boolean(item.directory);
    std::ofstream(folder / "Trash.json", std::ios::binary) << VisualScriptJson::Dump(manifest, true);
    fs::rename(source, target, ec);
    if (ec) {
        error = "ゴミ箱へ移せません（ほかのソフトで開いていませんか）: " + ec.message();
        fs::remove_all(folder, ec);
        return false;
    }
    const auto meta = fs::path(source) += ".meta";
    if (fs::exists(meta, ec)) {
        fs::rename(meta, fs::path(target) += ".meta", ec);
        if (ec) {
            std::error_code ignored;
            fs::rename(target, source, ignored); // Keep the pair together.
            error = ".metaファイルを移せません: " + ec.message();
            fs::remove_all(folder, ignored);
            return false;
        }
    }
    error.clear();
    return true;
}

std::vector<AssetTrash::Item> AssetTrash::List(const std::string& projectRoot) {
    std::vector<Item> items;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(TrashRoot(projectRoot), ec)) {
        if (!entry.is_directory()) continue;
        Json manifest;
        std::string error;
        if (!VisualScriptJson::JsonParser(ReadAll(entry.path() / "Trash.json")).Parse(manifest, error)) continue;
        const auto* original = manifest.Find("original");
        if (original == nullptr || original->type != Json::Type::String) continue;
        Item item;
        item.id = T(entry.path().filename());
        item.originalPath = original->string;
        item.when = When(item.id);
        if (const auto* directory = manifest.Find("directory"); directory != nullptr && directory->type == Json::Type::Boolean) {
            item.directory = directory->boolean;
        }
        items.push_back(std::move(item));
    }
    // Newest first.
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.id > b.id; });
    return items;
}

bool AssetTrash::Restore(const std::string& projectRoot, const Item& item, std::string& error) {
    std::error_code ec;
    const auto folder = TrashRoot(projectRoot) / P(item.id);
    const auto from = folder / P(item.originalPath);
    const auto to = P(projectRoot) / P(item.originalPath);
    if (item.id.find_first_of("/\\") != std::string::npos || item.originalPath.rfind("..", 0) == 0 || !fs::exists(from, ec)) {
        error = "ゴミ箱の中身が見つかりません。";
        return false;
    }
    if (fs::exists(to, ec)) {
        error = "同じ名前のファイルがもう元の場所にあります: " + item.originalPath;
        return false;
    }
    fs::create_directories(to.parent_path(), ec);
    fs::rename(from, to, ec);
    if (ec) {
        error = "元に戻せません: " + ec.message();
        return false;
    }
    if (fs::exists(fs::path(from) += ".meta", ec) && !fs::exists(fs::path(to) += ".meta", ec)) {
        fs::rename(fs::path(from) += ".meta", fs::path(to) += ".meta", ec);
    }
    fs::remove_all(folder, ec);
    error.clear();
    return true;
}

bool AssetTrash::Empty(const std::string& projectRoot, std::string& error) {
    std::error_code ec;
    fs::remove_all(TrashRoot(projectRoot), ec);
    if (ec) {
        error = "ゴミ箱を空にできません: " + ec.message();
        return false;
    }
    error.clear();
    return true;
}
