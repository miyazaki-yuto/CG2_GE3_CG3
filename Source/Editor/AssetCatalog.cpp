#include "AssetCatalog.h"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <system_error>
#include <fstream>
#include "VisualScriptJson.h"
namespace {
std::string Lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}
} // namespace
namespace AssetPaths {
std::filesystem::path From(const std::string& value) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(value.data()), value.size()));
}
std::string Text(const std::filesystem::path& value) {
    const auto bytes = value.generic_u8string();
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
std::string Key(const std::string& value) {
    std::error_code ec;
    auto path = std::filesystem::weakly_canonical(From(value), ec);
    if (ec)
        path = std::filesystem::absolute(From(value), ec).lexically_normal();
    return Lower(Text(path));
}
bool Inside(const std::string& root, const std::string& value) {
    const auto base = Key(root), path = Key(value);
    return path == base || path.starts_with(base.ends_with("/") ? base : base + "/");
}
std::string Stamp(const std::string& value) {
    std::error_code ec;
    const auto path = From(value);
    const auto time = std::filesystem::last_write_time(path, ec);
    if (ec)
        return "missing";
    const auto size =
        std::filesystem::is_regular_file(path, ec) ? std::filesystem::file_size(path, ec) : 0;
    return std::to_string(time.time_since_epoch().count()) + ":" + std::to_string(size);
}
} // namespace AssetPaths
AssetCatalog::Snapshot AssetCatalog::Scan(const std::string& root) {
    Snapshot result;
    std::error_code ec;
    const auto base = std::filesystem::absolute(AssetPaths::From(root), ec);
    if (ec || !std::filesystem::is_directory(base, ec)) {
        result.error = "アセットフォルダーが見つかりません。";
        return result;
    }
    for (std::filesystem::recursive_directory_iterator
             it(base, std::filesystem::directory_options::skip_permission_denied, ec),
         end;
         it != end; it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        const auto path = it->path();
        if (it->is_symlink(ec) || !AssetPaths::Inside(root, AssetPaths::Text(path))) {
            if (it->is_directory(ec))
                it.disable_recursion_pending();
            continue;
        }
        const auto extension = Lower(AssetPaths::Text(path.extension()));
        if (extension == ".meta") {
            result.signature += AssetPaths::Text(path) + AssetPaths::Stamp(AssetPaths::Text(path));
            continue;
        }
        if (!it->is_regular_file(ec) && !it->is_directory(ec))
            continue;
        Entry entry;
        entry.path = AssetPaths::Text(path);
        entry.relative = AssetPaths::Text(path.lexically_relative(base));
        entry.name = AssetPaths::Text(path.filename());
        entry.directory = it->is_directory(ec);
        entry.stamp = AssetPaths::Stamp(entry.path);
        entry.key = AssetPaths::Key(entry.path);
        entry.parentKey = AssetPaths::Key(AssetPaths::Text(path.parent_path()));
        entry.searchKey = Lower(entry.name + " " + entry.relative);
        if (!entry.directory) {
            AssetType detected;
            if (AssetManager::DetectType(entry.path, detected) &&
                (detected == AssetType::ShaderGraph||static_cast<int>(detected)>=static_cast<int>(AssetType::AssetGuide)))
                entry.type = detected;
            else if (extension == ".json") {
                const auto size = std::filesystem::file_size(path, ec);
                if (!ec && size <= 16u * 1024u * 1024u) {
                    std::ifstream input(path, std::ios::binary);
                    const std::string text{std::istreambuf_iterator<char>(input),
                                           std::istreambuf_iterator<char>()};
                    VisualScriptJson::JsonValue json;
                    std::string error;
                    if (VisualScriptJson::JsonParser(text).Parse(json, error)) {
                        const auto* format = json.Find("format");
                        if (format && format->string == "CG2Scene")
                            entry.type = AssetType::Scene;
                    } else
                        entry.error = error;
                }
            } else {
                AssetType type;
                if (AssetManager::DetectType(entry.path, type))
                    entry.type = type;
            }
        }
        result.entries.push_back(std::move(entry));
    }
    std::sort(result.entries.begin(), result.entries.end(),
              [](const auto& a, const auto& b) { return a.relative < b.relative; });
    for (const auto& entry : result.entries)
        result.signature += entry.relative + entry.stamp;
    return result;
}
void AssetCatalog::Initialize(AssetManager* assets) {
    assets_ = assets;
    entries_.clear();
    signature_.clear();
    revision_ = 0;
}
void AssetCatalog::Adopt(Snapshot result) {
    if (result.signature == signature_)
        return;
    signature_ = std::move(result.signature);
    entries_ = std::move(result.entries);
    if (assets_)
        assets_->RefreshAssets();
    for (auto& entry : entries_)
        if (!entry.directory && entry.type)
            entry.guid = assets_ ? assets_->FindGuidByPath(entry.path) : std::string{};
    ++revision_;
}
bool AssetCatalog::Refresh(std::string& error) {
    if (!assets_) {
        error = "AssetManagerが必要です。";
        return false;
    }
    auto result = Scan(assets_->GetAssetRootDirectory());
    if (!result.error.empty()) {
        error = result.error;
        return false;
    }
    Adopt(std::move(result));
    error.clear();
    return true;
}
void AssetCatalog::RequestRefresh() {
    if (assets_ && !pending_.valid()) {
        const auto root = assets_->GetAssetRootDirectory();
        pending_ = std::async(std::launch::async, [root] {
            try {
                return Scan(root);
            } catch (const std::exception& e) {
                Snapshot result;
                result.error = e.what();
                return result;
            }
        });
    }
}
bool AssetCatalog::Poll(std::string& error) {
    if (!pending_.valid() ||
        pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return false;
    auto result = pending_.get();
    if (!result.error.empty()) {
        error = result.error;
        return false;
    }
    const bool changed = signature_ != result.signature;
    Adopt(std::move(result));
    return changed;
}
std::vector<const AssetCatalog::Entry*> AssetCatalog::Query(const std::string& folder,
                                                            const std::string& search, int type,
                                                            bool recursive) const {
    std::vector<const Entry*> result;
    const auto query = Lower(search), folderKey = AssetPaths::Key(folder);
    for (const auto& entry : entries_) {
        if (!entry.key.starts_with(folderKey + "/"))
            continue;
        if (!recursive && query.empty() && entry.parentKey != folderKey)
            continue;
        if (type >= 0 && (entry.directory || !entry.type || static_cast<int>(*entry.type) != type))
            continue;
        if (!query.empty() && entry.searchKey.find(query) == std::string::npos)
            continue;
        result.push_back(&entry);
    }
    std::stable_sort(result.begin(), result.end(), [](auto* a, auto* b) {
        return a->directory != b->directory ? a->directory : a->name < b->name;
    });
    return result;
}
const AssetCatalog::Entry* AssetCatalog::Find(const std::string& path) const {
    const auto key = AssetPaths::Key(path);
    for (const auto& entry : entries_)
        if (entry.key == key)
            return &entry;
    return nullptr;
}
std::string AssetCatalog::Register(const std::string& path, std::string& error) {
    auto* entry = const_cast<Entry*>(Find(path));
    if (!assets_ || !entry || !entry->type || entry->directory) {
        error = "対応するアセットを選択してください。";
        return {};
    }
    const auto guid = assets_->Import(entry->path, *entry->type, &error);
    if (!guid.empty()) {
        entry->guid = guid;
        entry->error.clear();
    } else
        entry->error = error;
    return guid;
}
